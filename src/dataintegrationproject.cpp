#include <cppsqlx/dataintegrationproject.hpp>
#include <filesystem>
#include <fstream>
#include <chrono>

namespace cppsqlx
{

    void DataIntegrationProject::resolveDependencies()
    {
        // Resolve tasks in project jobs before copying those jobs into workflows.
        for (auto &[jobName, job] : jobs_)
        {
            for (auto &[pos, taskPtr] : job.tasks())
            {
                if (taskPtr && tasks_.contains(taskPtr->name()))
                {
                    taskPtr = std::make_shared<Task>(tasks_.at(taskPtr->name()));
                }
            }
        }

        // Copy the resolved jobs into workflows so they use the project tasks too.
        for (auto &[wfName, wf] : workflows_)
        {
            for (auto &jobPtr : wf.jobs())
            {
                if (jobPtr)
                {
                    const auto jobIt = jobs_.find(jobPtr->name());
                    if (jobIt != jobs_.end())
                    {
                        jobPtr = std::make_shared<Job>(jobIt->second);
                    }
                }
            }
        }
    }

    std::expected<void, std::string> DataIntegrationProject::validate() const
    {
        for (const auto &[key, conn] : physicalConnections_)
            if (key != conn.name_)
                return std::unexpected("Physical connection key '" + key + "' does not match its name");
        for (const auto &[key, ds] : datasets_)
            if (key != ds.name())
                return std::unexpected("Dataset key '" + key + "' does not match its name");
        for (const auto &[key, task] : tasks_)
            if (key != task.name())
                return std::unexpected("Task key '" + key + "' does not match its name");
        for (const auto &[key, job] : jobs_)
            if (key != job.name())
                return std::unexpected("Job key '" + key + "' does not match its name");
        for (const auto &[key, workflow] : workflows_)
        {
            if (key != workflow.name())
                return std::unexpected("Workflow key '" + key + "' does not match its name");
            for (const auto &job : workflow.jobs())
            {
                if (!job)
                    return std::unexpected("Workflow '" + key + "' contains a null job reference");
            }
        }
        for (const auto &[jobName, job] : jobs_)
            for (const auto &[position, task] : job.tasks())
            {
                if (!task)
                    return std::unexpected("Job '" + jobName + "' contains a null task reference");
            }

        for (const auto &folder : folders_)
        {
            if (!isValidFolderPath(folder))
                return std::unexpected("Invalid folder path '" + folder + "'");
            size_t separator = folder.find('/');
            while (separator != std::string::npos)
            {
                const std::string parent = folder.substr(0, separator);
                if (!folders_.contains(parent))
                    return std::unexpected("Folder '" + folder + "' is missing parent folder '" + parent + "'");
                separator = folder.find('/', separator + 1);
            }
        }
        for (const auto &[queryName, folder] : queryFolders_)
        {
            if (!isValidFolderPath(folder) || !folders_.contains(folder))
                return std::unexpected("Query '" + queryName + "' references invalid or missing folder '" + folder + "'");
        }
        return {};
    }

    std::expected<void, std::string> DataIntegrationProject::saveToDisk(
        int indent,
        const std::string &customPath,
        const std::string &customFilename) const
    {
        if (auto validation = validate(); !validation)
            return std::unexpected("DataIntegrationProject::saveToDisk validation failed: " + validation.error());

        // 1. Détermination du dossier cible (priorité au chemin personnalisé s'il est fourni)
        std::string finalFolderPath = customPath.empty() ? path_ : customPath;

        if (finalFolderPath.empty())
        {
            return std::unexpected("DataIntegrationProject::saveToDisk failed: No target directory specified (path_ is empty)");
        }

        try
        {
            std::filesystem::path dirPath(finalFolderPath);

            // 2. Création physique de toute l'arborescence s'il n'existe pas sur Fedora
            std::filesystem::create_directories(dirPath);

            // 3. Construction du chemin complet du fichier final
            const std::filesystem::path filePath = dirPath / customFilename;
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            const std::filesystem::path temporaryPath = filePath.string() + ".tmp." + std::to_string(stamp);

            std::ofstream file(temporaryPath, std::ios::out | std::ios::trunc);
            if (!file.is_open())
            {
                return std::unexpected("Failed to open temporary file for writing at: " + temporaryPath.string());
            }

            // 4. Écriture du JSON selon l'indentation choisie (-1 = compact, >0 = indenté)
            file << cppsqlx::io::dump(*this, indent);
            file.flush();
            if (!file)
            {
                file.close();
                std::filesystem::remove(temporaryPath);
                return std::unexpected("Failed while writing project file: " + filePath.string());
            }
            file.close();
            if (file.fail())
            {
                std::filesystem::remove(temporaryPath);
                return std::unexpected("Failed while closing project file: " + filePath.string());
            }
            std::filesystem::rename(temporaryPath, filePath);

            return {};
        }
        catch (const std::exception &e)
        {
            return std::unexpected(std::string("DataIntegrationProject::saveToDisk exception: ") + e.what());
        }
    }

    std::expected<DataIntegrationProject, std::string> DataIntegrationProject::loadFromDisk(
        const std::string &filePath)
    {
        if (filePath.empty())
        {
            return std::unexpected("DataIntegrationProject::loadFromDisk failed: File path is empty");
        }

        try
        {
            std::filesystem::path targetFile(filePath);

            // 1. Vérification de sécurité physique
            if (!std::filesystem::exists(targetFile))
            {
                return std::unexpected("Project file does not exist: " + filePath);
            }

            if (!std::filesystem::is_regular_file(targetFile))
            {
                return std::unexpected("Specified path is not a valid file: " + filePath);
            }

            // 2. Lecture du flux de données
            std::ifstream file(targetFile);
            if (!file.is_open())
            {
                return std::unexpected("Failed to open project file for reading: " + filePath);
            }

            // 3. Parsing de la chaîne JSON globale
            nlohmann::json parsedJson;
            file >> parsedJson;
            file.close();

            // 4. Reconstruction polymorphe et récursive de tout l'arbre du projet
            return DataIntegrationProject::fromJSON(parsedJson);
        }
        catch (const std::exception &e)
        {
            return std::unexpected(std::string("DataIntegrationProject::loadFromDisk exception: ") + e.what());
        }
    }

    json DataIntegrationProject::toJSON() const
    {
        json j;
        j["name"] = name_;
        j["path"] = path_;
        j["folders"] = folders_;
        j["query_folders"] = queryFolders_;

        // 1. Physical Connections
        json jsonPhys = json::object();
        for (const auto &[name, conn] : physicalConnections_)
        {
            jsonPhys[name] = conn.toJSON();
        }
        j["physical_connections"] = jsonPhys;

        // 2. Logical Connections
        json jsonLog = json::object();
        for (const auto &[name, conn] : logicalConnections_)
        {
            jsonLog[name] = conn.toJSON();
        }
        j["logical_connections"] = jsonLog;

        // 3. Queries (std::variant)
        json jsonQueries = json::object();
        for (const auto &[name, qVariant] : queries_)
        {
            std::visit(overloads{[&](const SelectQuery &q)
                                 { jsonQueries[name] = {{"type", "SelectQuery"}, {"data", q.toJSON()}}; },
                                 [&](const InsertQuery &q)
                                 { jsonQueries[name] = {{"type", "InsertQuery"}, {"data", q.toJSON()}}; },
                                 [&](const CTASQuery &q)
                                 { jsonQueries[name] = {{"type", "CTASQuery"}, {"data", q.toJSON()}}; },
                                 [&](const UpdateQuery &q)
                                 { jsonQueries[name] = {{"type", "UpdateQuery"}, {"data", q.toJSON()}}; },
                                 [&](const DeleteQuery &q)
                                 { jsonQueries[name] = {{"type", "DeleteQuery"}, {"data", q.toJSON()}}; },
                                 [&](const DropTableQuery &q)
                                 { jsonQueries[name] = {{"type", "DropTableQuery"}, {"data", q.toJSON()}}; },
                                 [&](const TruncateTableQuery &q)
                                 { jsonQueries[name] = {{"type", "TruncateTableQuery"}, {"data", q.toJSON()}}; }},
                       qVariant);
        }
        j["queries"] = jsonQueries;

        // 4. Datasets
        json jsonDS = json::object();
        for (const auto &[name, ds] : datasets_)
        {
            jsonDS[name] = ds.toJSON();
        }
        j["datasets"] = jsonDS;

        // 5. Tasks
        json jsonTasks = json::object();
        for (const auto &[name, t] : tasks_)
        {
            jsonTasks[name] = t.toJSON();
        }
        j["tasks"] = jsonTasks;

        // 6. Jobs
        json jsonJobs = json::object();
        for (const auto &[name, jb] : jobs_)
        {
            jsonJobs[name] = jb.toJSON();
        }
        j["jobs"] = jsonJobs;

        // 7. Workflows
        json jsonWfs = json::object();
        for (const auto &[name, wf] : workflows_)
        {
            jsonWfs[name] = wf.toJSON();
        }
        j["workflows"] = jsonWfs;

        return json{{"dataintegrationproject", j}};
    }

    std::expected<DataIntegrationProject, std::string> DataIntegrationProject::fromJSON(const json &j)
    {
        const json &data = j.contains("dataintegrationproject") ? j["dataintegrationproject"] : j;
        try
        {
            if (!data.is_object())
                return std::unexpected("DataIntegrationProject::fromJSON failed: project data must be an object");
            for (const char *section : {"physical_connections", "logical_connections", "queries", "datasets", "tasks", "jobs", "workflows", "query_folders"})
                if (data.contains(section) && !data[section].is_object())
                    return std::unexpected(std::string("DataIntegrationProject::fromJSON failed: '") + section + "' must be an object");
            if (data.contains("folders") && !data["folders"].is_array())
                return std::unexpected("DataIntegrationProject::fromJSON failed: 'folders' must be an array");

            DataIntegrationProject proj;
            proj.name_ = data.at("name").get<std::string>();
            proj.path_ = data.at("path").get<std::string>();

            // 1. Physical Connections
            if (data.contains("physical_connections") && data["physical_connections"].is_object())
            {
                for (const auto &[key, valJson] : data["physical_connections"].items())
                {
                    auto res = PhysicalConnection::fromJSON(valJson);
                    if (!res)
                        return std::unexpected("Project::fromJSON (physical_connections) -> " + res.error());
                    proj.physicalConnections_.insert_or_assign(key, std::move(*res));
                }
            }

            // 2. Logical Connections
            if (data.contains("logical_connections") && data["logical_connections"].is_object())
            {
                for (const auto &[key, valJson] : data["logical_connections"].items())
                {
                    auto res = LogicalConnection::fromJSON(valJson);
                    if (!res)
                        return std::unexpected("Project::fromJSON (logical_connections) -> " + res.error());
                    proj.logicalConnections_.insert_or_assign(key, std::move(*res));
                }
            }

            // 3. Queries (std::variant dynamic dispatch)

            if (data.contains("folders") && data["folders"].is_array())
            {
                for (const auto &folderJson : data["folders"])
                {
                    const auto folder = folderJson.get<std::string>();
                    if (!isValidFolderPath(folder))
                        return std::unexpected("DataIntegrationProject::fromJSON failed: invalid folder path '" + folder + "'");
                    proj.addFolderAndParents(folder);
                }
            }

            if (data.contains("query_folders") && data["query_folders"].is_object())
            {
                proj.queryFolders_ = data["query_folders"].get<std::map<std::string, std::string>>();
                // S'assure que chaque dossier référencé est aussi présent dans folders_
                for (const auto &[qName, folderPath] : proj.queryFolders_)
                {
                    if (!folderPath.empty())
                    {
                        if (!isValidFolderPath(folderPath))
                            return std::unexpected("DataIntegrationProject::fromJSON failed: invalid folder path '" + folderPath + "'");
                        proj.addFolderAndParents(folderPath);
                    }
                }
            }

            if (data.contains("queries") && data["queries"].is_object())
            {

                for (const auto &[key, valJson] : data["queries"].items())
                {
                    std::string type = valJson.at("type").get<std::string>();
                    const json &qData = valJson.at("data");

                    if (type == "SelectQuery")
                    {
                        auto res = SelectQuery::fromJSON(qData);
                        if (!res)
                            return std::unexpected("Project::fromJSON (query " + key + ") -> " + res.error());
                        proj.queries_.insert_or_assign(key, std::move(*res));
                    }
                    else if (type == "InsertQuery")
                    {
                        auto res = InsertQuery::fromJSON(qData);
                        if (!res)
                            return std::unexpected("Project::fromJSON (query " + key + ") -> " + res.error());
                        proj.queries_.insert_or_assign(key, std::move(*res));
                    }
                    else if (type == "CTASQuery" || type == "ctasquery")
                    {
                        auto res = CTASQuery::fromJSON(qData);
                        if (!res)
                            return std::unexpected("Project::fromJSON (query " + key + ") -> " + res.error());
                        proj.queries_.insert_or_assign(key, std::move(*res));
                    }

                    else if (type == "UpdateQuery")
                    {
                        auto res = UpdateQuery::fromJSON(qData);
                        if (!res)
                            return std::unexpected("Project::fromJSON (query " + key + ") -> " + res.error());
                        proj.queries_.insert_or_assign(key, std::move(*res));
                    }
                    else if (type == "DropTableQuery")
                    {
                        auto res = DropTableQuery::fromJSON(qData);
                        if (!res)
                            return std::unexpected("Project::fromJSON (query " + key + ") -> " + res.error());
                        proj.queries_.insert_or_assign(key, std::move(*res));
                    }
                    else if (type == "TruncateTableQuery" || type == "truncatetablequery")
                    {
                        auto res = TruncateTableQuery::fromJSON(qData);
                        if (!res)
                            return std::unexpected("Project::fromJSON (query " + key + ") -> " + res.error());
                        proj.queries_.insert_or_assign(key, std::move(*res));
                    }
                    else if (type == "DeleteQuery")
                    {
                        auto res = DeleteQuery::fromJSON(qData);
                        if (!res)
                            return std::unexpected("Project::fromJSON (query " + key + ") -> " + res.error());
                        proj.queries_.insert_or_assign(key, std::move(*res));
                    }
                    else
                    {
                        return std::unexpected("Project::fromJSON (query " + key + "): unsupported query type '" + type + "'");
                    }
                }
            }

            // 4. Datasets
            if (data.contains("datasets") && data["datasets"].is_object())
            {
                for (const auto &[key, valJson] : data["datasets"].items())
                {
                    auto res = Dataset::fromJSON(valJson);
                    if (!res)
                        return std::unexpected("Project::fromJSON (datasets) -> " + res.error());
                    proj.datasets_.insert_or_assign(key, std::move(*res));
                }
            }

            // 5. Tasks
            if (data.contains("tasks") && data["tasks"].is_object())
            {
                for (const auto &[key, valJson] : data["tasks"].items())
                {
                    auto res = Task::fromJSON(valJson);
                    if (!res)
                        return std::unexpected("Project::fromJSON (tasks) -> " + res.error());
                    proj.tasks_.insert_or_assign(key, std::move(*res));
                }
            }

            // 6. Jobs
            if (data.contains("jobs") && data["jobs"].is_object())
            {
                for (const auto &[key, valJson] : data["jobs"].items())
                {
                    auto res = Job::fromJSON(valJson);
                    if (!res)
                        return std::unexpected("Project::fromJSON (jobs) -> " + res.error());
                    proj.jobs_.insert_or_assign(key, std::move(*res));
                }
            }

            // 7. Workflows
            if (data.contains("workflows") && data["workflows"].is_object())
            {
                for (const auto &[key, valJson] : data["workflows"].items())
                {
                    auto res = Workflow::fromJSON(valJson);
                    if (!res)
                        return std::unexpected("Project::fromJSON (workflows) -> " + res.error());
                    proj.workflows_.insert_or_assign(key, std::move(*res));
                }
            }

            if (auto validation = proj.validate(); !validation)
                return std::unexpected("DataIntegrationProject::fromJSON validation failed: " + validation.error());
            return proj;
        }
        catch (const std::exception &e)
        {
            return std::unexpected(std::string("DataIntegrationProject::fromJSON failed: ") + e.what());
        }
    }

} // namespace cppsqlx
