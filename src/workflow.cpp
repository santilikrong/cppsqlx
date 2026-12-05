#include <cppsqlx/workflow.hpp>
#include "cppsqlx/logger.hpp"

namespace cppsqlx
{

    json Workflow::toJSON() const
    {
        json jsonJobs = json::array();
        for (const auto &jobPtr : jobs_)
        {
            if (jobPtr)
            {
                jsonJobs.push_back(jobPtr->toJSON());
            }
        }

        json workflowJson{{"name", name_}, {"context", context_.toJSON()}, {"jobs", jsonJobs}};
        if (!forEachVariable_.empty())
            workflowJson["for_each"] = {{"variable", forEachVariable_}, {"values", forEachValues_}};
        return json{{"workflow", std::move(workflowJson)}};
    }

    std::expected<Workflow, std::string> Workflow::fromJSON(const json &j)
    {
        const json &data = j.contains("workflow") ? j["workflow"] : j;

        try
        {
            std::string name = data.at("name").get<std::string>();
            Workflow wf(std::move(name));

            if (data.contains("for_each"))
            {
                const auto &loop = data.at("for_each");
                if (!loop.is_object() || !loop.contains("variable") || !loop.contains("values") || !loop.at("values").is_array())
                    return std::unexpected("Workflow::fromJSON: 'for_each' must contain a variable and an array of values");
                std::vector<std::string> values;
                for (const auto &value : loop.at("values"))
                {
                    if (!value.is_string())
                        return std::unexpected("Workflow::fromJSON: for_each values must be strings");
                    values.push_back(value.get<std::string>());
                }
                if (auto loopRes = wf.setForEach(loop.at("variable").get<std::string>(), std::move(values)); !loopRes)
                    return std::unexpected(loopRes.error());
            }

            // Reconstruction de l'objet ConnectionContext
            if (data.contains("context"))
            {
                auto ctxRes = ConnectionContext::fromJSON(data["context"]);
                if (!ctxRes)
                    return std::unexpected("Workflow::fromJSON -> " + ctxRes.error());
                wf.context_ = std::move(*ctxRes);
            }

            // Reconstruction de la liste de Jobs (std::list<shared_ptr<Job>>)
            if (data.contains("jobs") && data["jobs"].is_array())
            {
                for (const auto &jobJson : data["jobs"])
                {
                    auto jobRes = Job::fromJSON(jobJson);
                    if (!jobRes)
                        return std::unexpected("Workflow::fromJSON (jobs) -> " + jobRes.error());
                    wf.jobs_.push_back(std::make_shared<Job>(std::move(*jobRes)));
                }
            }

            return wf;
        }
        catch (const std::exception &e)
        {
            return std::unexpected(std::string("Workflow::fromJSON failed: ") + e.what());
        }
    }

    void Workflow::run(const LogicalConnection &logicalConn, 
                       const std::string &environmentContext, 
                       JobStateCallback onJobStateChange)
    {
        auto physConfigRes = logicalConn.getConfiguration(environmentContext);
        if (!physConfigRes)
        {
            std::cerr << "[Workflow ERR] Impossible de démarrer : " << physConfigRes.error() << std::endl;
            return;
        }
        const auto &physConfig = *physConfigRes;
        std::string connStr = physConfig.toConnectionString();

        // Vérification rapide de la joignabilité du cluster avant de lancer les workers
        {
            auto testConn = std::make_shared<Connection>(connStr);
            if (auto connectRes = testConn->connect(); !connectRes)
            {
                std::cerr << "[Workflow ERR] Échec de connexion au cluster physique : " << connectRes.error() << std::endl;
                return;
            }
            testConn->close();
        }

        const size_t iterationCount = forEachVariable_.empty() ? 1 : forEachValues_.size();
        for (size_t iteration = 0; iteration < iterationCount; ++iteration)
        {
            std::map<std::string, std::string> variables;
            if (!forEachVariable_.empty())
                variables.emplace(forEachVariable_, forEachValues_[iteration]);

            // Job dependency results are scoped to one iteration.
            std::map<std::string, JobResult> workflowContext;
            std::list<std::shared_ptr<Job>> remainingJobs = jobs_;
            std::mutex contextMutex;
            std::condition_variable cv;
            size_t activeWorkers = 0;
            std::vector<std::jthread> workerThreads;

            while (true)
            {
                std::vector<std::shared_ptr<Job>> jobsToLaunch;

                {
                    std::lock_guard<std::mutex> lock(contextMutex);
                    for (auto it = remainingJobs.begin(); it != remainingJobs.end();)
                    {
                        if ((*it)->canExecute(workflowContext))
                        {
                            jobsToLaunch.push_back(*it);
                            it = remainingJobs.erase(it);
                        }
                        else
                        {
                            ++it;
                        }
                    }
                }

                for (const auto &jobPtr : jobsToLaunch)
                {
                    {
                        std::lock_guard<std::mutex> lock(contextMutex);
                        activeWorkers++;
                    }

                    if (onJobStateChange)
                        onJobStateChange(jobPtr->name(), JobStatus::Running, "Exécution parallèle en cours...");

                    workerThreads.emplace_back([jobPtr, connStr, &workflowContext, &contextMutex, &cv, &activeWorkers, onJobStateChange, variables]()
                    {
                        JobResult result;
                        auto workerConn = std::make_shared<Connection>(connStr);

                        if (auto connRes = workerConn->connect(); !connRes)
                        {
                            result = JobResult{jobPtr->name(), JobStatus::Failed, "Échec de connexion worker : " + connRes.error()};
                        }
                        else
                        {
                            result = jobPtr->execute(workerConn, onJobStateChange, variables);
                            workerConn->close();
                        }

                        if (onJobStateChange)
                            onJobStateChange(jobPtr->name(), result.status, result.message);

                        {
                            std::lock_guard<std::mutex> lock(contextMutex);
                            workflowContext[jobPtr->name()] = std::move(result);
                            activeWorkers--;
                        }
                        cv.notify_one();
                    });
                }

                std::unique_lock<std::mutex> lock(contextMutex);
                if (remainingJobs.empty() && activeWorkers == 0)
                    break;

                if (jobsToLaunch.empty())
                {
                    if (activeWorkers == 0 && !remainingJobs.empty())
                    {
                        for (const auto& blockedJob : remainingJobs)
                        {
                            if (onJobStateChange)
                                onJobStateChange(blockedJob->name(), JobStatus::NotStarted, "En attente (dépendance non satisfaite)");
                        }
                        break;
                    }
                    cv.wait(lock);
                }
            }
        }
    }

} // namespace cppsqlx
