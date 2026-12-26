#pragma once

#include "APP/Library.h"
#include "Lua/LuaVM.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace LuaLauncher
{
    struct InstallReport
    {
        std::vector<std::string> registered;
        std::size_t loadedLibraries = 0;
        bool alreadyInstalled = false;
        std::string fatalError;

        bool Ok() const noexcept { return fatalError.empty(); }
    };

    // 拥有 LuaVM 和它加载的全部模块 DLL。
    // 成员声明顺序保证析构时先关闭 Lua，再释放 DLL。
    class ModuleHost
    {
    public:
        ModuleHost() = default;
        ~ModuleHost() = default;

        ModuleHost(const ModuleHost &) = delete;
        ModuleHost &operator=(const ModuleHost &) = delete;

        X_Y::LuaVM &Vm() noexcept { return m_Vm; }

        // 注册全局 install(source)。本地 DLL 路径是相对路径时按 baseDirectory 解析。
        void RegisterInstall(std::filesystem::path baseDirectory);

    private:
        InstallReport InstallFile(const std::filesystem::path &dllPath);

        // 必须先于 m_Vm 声明。反向析构：m_Vm 先关 Lua，m_Libraries 后卸载 DLL。
        std::vector<X_Y::App::Library> m_Libraries;
        // 规范化路径 -> 该 DLL 登记的模块名；重复 install 同一个文件时直接复用。
        std::unordered_map<std::string, std::vector<std::string>> m_Installed;
        X_Y::LuaVM m_Vm;
    };
}
