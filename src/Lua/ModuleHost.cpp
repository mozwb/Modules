#include "ModuleHost.h"

#include "Lua/LuaModule.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace LuaLauncher
{
    namespace
    {
        struct PendingModule
        {
            std::string name;
            X_Y::ModuleFactoryFunction factory;
            std::vector<std::string> dependencies;
        };

        std::string Lower(std::string text)
        {
            std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch)
                           { return static_cast<char>(std::tolower(ch)); });
            return text;
        }

        bool HasSupportedExtension(const std::filesystem::path &path)
        {
            const std::string extension = Lower(path.extension().string());
#if defined(_WIN32)
            return extension == ".dll";
#else
            return extension == ".so" || extension == ".dylib";
#endif
        }

        X_Y::ModuleFactoryFunction MakeDeferredFactory(sol::protected_function factory,
                                                       const std::string &name)
        {
            return [factory = std::move(factory), name](sol::state_view lua) mutable -> sol::table
            {
                sol::protected_function_result result = factory(lua);
                if (!result.valid())
                {
                    sol::error failure = result;
                    throw std::runtime_error("module factory '" + name + "' failed: " +
                                             failure.what());
                }

                sol::object value = result.get<sol::object>();
                if (value.get_type() != sol::type::table)
                    throw std::runtime_error("module factory '" + name +
                                             "' did not return a table");
                return value.as<sol::table>();
            };
        }
    }

    InstallReport ModuleHost::InstallFile(const std::filesystem::path &dllPath)
    {
        InstallReport report;

        std::error_code ec;
        if (!std::filesystem::is_regular_file(dllPath, ec) || ec)
        {
            report.fatalError = "file does not exist or is not a regular file: " +
                                dllPath.string();
            return report;
        }
        if (!HasSupportedExtension(dllPath))
        {
            report.fatalError = "unsupported module file type: " + dllPath.string();
            return report;
        }

        const std::filesystem::path canonical = std::filesystem::weakly_canonical(dllPath, ec);
        if (ec)
        {
            report.fatalError = "cannot resolve module path: " + dllPath.string() + ": " +
                                ec.message();
            return report;
        }
        const std::string pathKey = canonical.generic_string();
        const std::string fileName = canonical.filename().string();

        const auto installed = m_Installed.find(pathKey);
        if (installed != m_Installed.end())
        {
            report.registered = installed->second;
            report.alreadyInstalled = true;
            return report;
        }

        // 故意一直持有句柄：模块表里的函数和 userdata 都指向 DLL 的代码。
        m_Libraries.emplace_back();
        X_Y::App::Library &library = m_Libraries.back();

        std::string error;
        if (!library.Open(canonical.string(), &error))
        {
            m_Libraries.pop_back();
            report.fatalError = "failed to load module DLL '" + fileName +
                                "' (missing native dependency or invalid DLL): " + error;
            return report;
        }
        report.loadedLibraries = 1;

        void *symbol = library.Symbol(X_Y::LuaModule::kRegisterEntry);
        if (!symbol)
        {
            report.fatalError = "DLL '" + fileName + "' does not export '" +
                                std::string(X_Y::LuaModule::kRegisterEntry) + "'";
            return report;
        }

        const auto registerModules = reinterpret_cast<X_Y::LuaModule::RegisterFn>(symbol);

        // 本次调用的暂存区。入口只登记工厂描述，不创建模块表/usertype。
        sol::table incoming = m_Vm.State().create_table();
        try
        {
            registerModules(m_Vm.State(), incoming);
        }
        catch (const std::exception &exception)
        {
            report.fatalError = "registration failed in '" + fileName + "': " +
                                exception.what();
            return report;
        }
        catch (...)
        {
            report.fatalError = "registration failed in '" + fileName +
                                "' with an unknown exception";
            return report;
        }

        std::vector<PendingModule> pending;
        for (const auto &kv : incoming)
        {
            sol::object key = kv.first;
            sol::object value = kv.second;

            if (key.get_type() != sol::type::string ||
                value.get_type() != sol::type::table)
            {
                report.fatalError = "invalid registration in '" + fileName +
                                    "': module names must be strings and values must be tables";
                return report;
            }

            const std::string name = key.as<std::string>();
            if (name.empty())
            {
                report.fatalError = "invalid registration in '" + fileName +
                                    "': empty module name";
                return report;
            }

            sol::table module = value.as<sol::table>();
            sol::object marker = module[X_Y::LuaModule::kDescriptorKey];
            const bool isDescriptor = marker.get_type() == sol::type::boolean &&
                                      marker.as<bool>();

            PendingModule item;
            item.name = name;

            if (!isDescriptor)
            {
                // 兼容旧约定：modules["name"] = 已经创建好的 Lua 表，无依赖。
                item.factory = [module](sol::state_view)
                { return module; };
                pending.push_back(std::move(item));
                continue;
            }

            sol::object factoryObject = module[X_Y::LuaModule::kFactoryKey];
            if (factoryObject.get_type() != sol::type::function)
            {
                report.fatalError = "invalid registration in '" + fileName + "' for module '" +
                                    name + "': factory must be a function";
                return report;
            }
            item.factory = MakeDeferredFactory(
                factoryObject.as<sol::protected_function>(), name);

            sol::object dependenciesObject = module[X_Y::LuaModule::kDependenciesKey];
            if (dependenciesObject.get_type() != sol::type::nil)
            {
                if (dependenciesObject.get_type() != sol::type::table)
                {
                    report.fatalError = "invalid registration in '" + fileName +
                                        "' for module '" + name +
                                        "': dependencies must be an array of strings";
                    return report;
                }

                sol::table dependencies = dependenciesObject.as<sol::table>();
                for (std::size_t index = 1;; ++index)
                {
                    sol::object dependency = dependencies[index];
                    if (dependency.get_type() == sol::type::nil)
                        break;
                    if (dependency.get_type() != sol::type::string)
                    {
                        report.fatalError = "invalid registration in '" + fileName +
                                            "' for module '" + name +
                                            "': dependencies must be an array of strings";
                        return report;
                    }
                    std::string dependencyName = dependency.as<std::string>();
                    if (dependencyName.empty())
                    {
                        report.fatalError = "invalid registration in '" + fileName +
                                            "' for module '" + name +
                                            "': dependency name cannot be empty";
                        return report;
                    }
                    item.dependencies.push_back(std::move(dependencyName));
                }
            }

            pending.push_back(std::move(item));
        }

        if (pending.empty())
        {
            report.fatalError = "DLL '" + fileName + "' registered no modules";
            return report;
        }

        // 先检查完整一批，避免重名/非法情况留下半套登记。
        for (const PendingModule &item : pending)
        {
            if (m_Vm.HasModule(item.name))
            {
                report.fatalError = "module '" + item.name + "' from '" + fileName +
                                    "' conflicts with an already installed module";
                return report;
            }
        }

        for (PendingModule &item : pending)
        {
            if (!m_Vm.RegisterModule(item.name, std::move(item.factory),
                                     std::move(item.dependencies)))
            {
                report.fatalError = "failed to register module '" + item.name + "' from '" +
                                    fileName + "'";
                return report;
            }
            report.registered.push_back(item.name);
        }

        m_Installed.emplace(pathKey, report.registered);
        return report;
    }

    void ModuleHost::RegisterInstall(std::filesystem::path baseDirectory)
    {
        std::error_code ec;
        const std::filesystem::path base = std::filesystem::absolute(baseDirectory, ec);
        if (ec)
            throw std::runtime_error("cannot resolve module install directory '" +
                                     baseDirectory.string() + "': " + ec.message());

        m_Vm.SetFunction("install", [this, base](std::string source) -> sol::table
                         {
            if (source.empty())
                throw std::runtime_error("install: source path cannot be empty");

            std::filesystem::path raw(source);
            const std::filesystem::path target = raw.is_absolute() ? raw : base / raw;
            InstallReport report = InstallFile(target);
            if (!report.Ok())
                throw std::runtime_error("install: " + report.fatalError);

            sol::table names = m_Vm.State().create_table();
            int index = 1;
            for (const std::string &name : report.registered)
                names[index++] = name;
            return names; });
    }
}
