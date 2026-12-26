#pragma once

/*
Lua 模块 DLL 的宿主约定（v1）。

模块 DLL 导出名为 RegisterLuaModules 的函数：

    void RegisterLuaModules(sol::state& lua, sol::table& modules);

宿主把一个本次加载专用的空表作为 modules 传入。推荐用 Declare：

    X_Y::LuaModule::Declare(modules, "stream", {"buffer"}, &RegisterStreamApi);

Declare 只登记“模块名 + 依赖 + 工厂”，不会立即创建模块表或 usertype。
工厂签名是 sol::table(sol::state_view)，在第一次 import 该模块、并且依赖
已经 import 完成后才调用。工厂里用 module.new_usertype 把 C++ 类型挂到
模块表上，不要用 lua.new_usertype 注册全局名字。

为了兼容，modules["name"] = table 仍然表示“已经创建好的无依赖模块”。

DLL 必须和宿主使用同一份 lua54 运行时、同一个工具链和构建配置。
入口内部不要让 C++ 异常穿出 DLL；宿主会在调用点兜底。
宿主持有 DLL 直到 LuaVM 销毁之后，模块不能要求被单独卸载。
*/

#include <sol/sol.hpp>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <type_traits>
#include <utility>

// std::filesystem::path 自带 begin/end，sol2 会把它的成员误当成容器迭代。
// path 在 Lua 绑定里只作为方法参数/返回值出现，不把它当容器暴露。
namespace sol
{
    template <>
    struct is_container<std::filesystem::path> : std::false_type
    {
    };
}

#if defined(_WIN32)
#define X_Y_LUA_MODULE_EXPORT extern "C" __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#define X_Y_LUA_MODULE_EXPORT extern "C" __attribute__((visibility("default")))
#else
#define X_Y_LUA_MODULE_EXPORT extern "C"
#endif

namespace X_Y::LuaModule
{
    inline constexpr const char *kRegisterEntry = "RegisterLuaModules";
    using RegisterFn = void (*)(sol::state &, sol::table &);

    // 描述表是宿主内部格式；普通模块表不会带这些保留键。
    inline constexpr const char *kDescriptorKey = "__xy_lua_module_v1";
    inline constexpr const char *kDependenciesKey = "dependencies";
    inline constexpr const char *kFactoryKey = "factory";

    template <typename Factory>
    sol::table Declare(sol::table &modules, const std::string &name,
                       std::initializer_list<const char *> dependencies,
                       Factory &&factory)
    {
        sol::state_view lua(modules.lua_state());
        sol::table descriptor = lua.create_table();
        descriptor[kDescriptorKey] = true;

        sol::table dependencyList = lua.create_table();
        int index = 1;
        for (const char *dependency : dependencies)
        {
            if (dependency == nullptr || *dependency == '\0')
                continue;
            dependencyList[index++] = std::string(dependency);
        }
        descriptor[kDependenciesKey] = dependencyList;
        descriptor[kFactoryKey] = std::forward<Factory>(factory);

        modules[name] = descriptor;
        return descriptor;
    }
}
