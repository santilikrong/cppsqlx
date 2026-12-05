#include "cppsqlx/job.hpp"
#include "cppsqlx/condition.hpp"
#include "cppsqlx/task.hpp"
#include <cppsqlx/connection.hpp>
#include <iostream>
#include "cppsqlx/logger.hpp"

namespace cppsqlx
{

bool Job::canExecute(const std::map<std::string, JobResult>& workflowContext) const
{
    for (const auto& req : requirements_) {
        if (!req.isSatisfied(workflowContext)) {
            return false;
        }
    }
    return true;
}

JobResult Job::execute(std::shared_ptr<Connection> connection,
    JobProgressCallback onProgress,
    const std::map<std::string, std::string> &variables)
{
    // 1. Récupération de l'instance du logger dédié aux Jobs
    auto logger = cppsqlx::Logger::instance().getLogger("cppsqlx.job");

    LOG4CXX_INFO(logger, "[Job: " << name_ << "] Démarrage de l'exécution du bloc de tâches (" << tasks_.size() << " tâches enregistrées)");

    // Itération séquentielle et ordonnée sur les tâches du Job
    for (const auto &[pos, taskPtr] : tasks_)
    {
        if (taskPtr)
        {
            LOG4CXX_INFO(logger, "[Job: " << name_ << "] Lance la tâche '" << taskPtr->name() << "'");

            auto taskRes = taskPtr->execute(connection, [&](int curStep, int totSteps, const std::string &stepName)
            {
                if (onProgress)
                {
                    onProgress(
                        name_,
                        JobStatus::Running,
                        "Step " + std::to_string(curStep) + "/" + std::to_string(totSteps) + " (" + stepName + ")");
                }
            }, variables);

            if (!taskRes)
            {
                std::cerr << "[Job: " << name_ << "] ECHEC CRITIQUE pos " << pos
                          << " ('" << taskPtr->name() << "') -> " << taskRes.error() << std::endl;

                LOG4CXX_ERROR(logger, "[Job: " << name_ << "] ÉCHEC CRITIQUE à la position " << pos
                                               << " lors de l'exécution de '" << taskPtr->name() << "' -> Erreur : " << taskRes.error());

                return JobResult{
                    name_,
                    JobStatus::Failed,
                    "Job failed at task pos " + std::to_string(pos) + ": " + taskRes.error()};
            }

            LOG4CXX_INFO(logger, "[Job: " << name_ << "] Tâche '" << taskPtr->name() << "' terminée avec succès");
        }
    }

    LOG4CXX_INFO(logger, "[Job: " << name_ << "] Exécution globale complétée avec SUCCÈS.");
    return JobResult{name_, JobStatus::Success, "Job executed successfully"};
}

json Job::toJSON() const
{
    json j;
    j["name"] = name_;
    j["x"] = x_;
    j["y"] = y_;

    json jsonReqs = json::array();
    for (const auto& cond : requirements_) {
        jsonReqs.push_back(cond.toJSON());
    }
    j["requirements"] = jsonReqs;

    json jsonTasks = json::array();
    for (const auto& [pos, taskPtr] : tasks_) {
        if (taskPtr) {
            json taskItem;
            taskItem["pos"] = pos;
            taskItem["task"] = taskPtr->toJSON();
            jsonTasks.push_back(taskItem);
        }
    }
    j["tasks"] = jsonTasks;

    return json{ {"job", j} };
}

std::expected<Job, std::string> Job::fromJSON(const json& j)
{
    const json& data = j.contains("job") ? j["job"] : j;
    try {
        Job job(data.at("name").get<std::string>());
        job.x_ = data.value("x", 0);
        job.y_ = data.value("y", 0);

        // 1. Reconstruction des tâches (Format tableau écrit par Job::toJSON)
        if (data.contains("tasks")) {
            if (data["tasks"].is_array()) {
                for (const auto& item : data["tasks"]) {
                    int pos = item.value("pos", 1);
                    const json& taskJson = item.contains("task") ? item["task"] : item;
                    auto taskRes = Task::fromJSON(taskJson);
                    if (!taskRes) return std::unexpected("Job::fromJSON (task) -> " + taskRes.error());
                    job.addTask(pos, std::make_shared<Task>(std::move(*taskRes)));
                }
            }
            else if (data["tasks"].is_object()) {
                for (const auto& [key, taskJson] : data["tasks"].items()) {
                    int pos = std::stoi(key);
                    auto taskRes = Task::fromJSON(taskJson);
                    if (!taskRes) return std::unexpected("Job::fromJSON (task) -> " + taskRes.error());
                    job.addTask(pos, std::make_shared<Task>(std::move(*taskRes)));
                }
            }
        }

        // 2. Reconstruction des conditions de dépendances ("requirements" écrit par Job::toJSON)
        const char* reqKey = data.contains("requirements") ? "requirements" : "conditions";
        if (data.contains(reqKey) && data[reqKey].is_array()) {
            for (const auto& condJson : data[reqKey]) {
                auto condRes = Condition::fromJSON(condJson);
                if (condRes) job.addCondition(std::move(*condRes));
            }
        }

        return job;
    }
    catch (const std::exception& e) {
        return std::unexpected(std::string("Job::fromJSON failed: ") + e.what());
    }
}


} // namespace cppsqlx
