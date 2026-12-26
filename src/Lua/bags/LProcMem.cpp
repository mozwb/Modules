#include "ProcessMemory/ProcessMemory.h"
#include "Lua/LuaVM.h"
#include "Lua/LuaModule.h"

namespace X_Y
{
    sol::table RegisterProcessMemoryApi(sol::state_view lua)
    {
        sol::table mod = lua.create_table();

        // 工厂函数：和你 C++ 的 Create / Destroy 对应
        mod["Create"] = [&lua]() -> ProcessMemory *
        {
            return CreateProcessMemory();
        };
        mod["Destroy"] = [](ProcessMemory *ptr)
        {
            DestroyProcessMemory(ptr);
        };

        // 注册用户类型 ProcessMemory
        mod.new_usertype<ProcessMemory>("ProcessMemory",
                                        // 注意：构造函数不对外暴露，统一走 Create
                                        sol::no_constructor,

                                        "Attach", sol::overload(static_cast<bool (ProcessMemory::*)(uint32_t)>(&ProcessMemory::Attach), static_cast<bool (ProcessMemory::*)(const std::string &)>(&ProcessMemory::Attach)), "Detach", &ProcessMemory::Detach, "IsAttached", &ProcessMemory::IsAttached,

                                        // Raw 读写：Lua 侧传入地址 + Buffer 对象
                                        "ReadRaw", [](ProcessMemory &self, uintptr_t address, Buffer *buf, size_t bytes) -> bool
                                        {
                if (!buf)
                    return false;
                return self.ReadRaw(address, buf, bytes); }, "WriteRaw", [](ProcessMemory &self, uintptr_t address, const Buffer *buf, size_t bytes) -> bool
                                        {
                if (!buf)
                    return false;
                return self.WriteRaw(address, buf, bytes); },

                                        // 模板 Read<T> / Write<T> 不能直接绑定，包装常用基础类型
                                        "ReadU8", [](ProcessMemory &self, uintptr_t addr) -> std::optional<uint8_t>
                                        {
                uint8_t v{};
                if (self.Read(addr, v)) return v;
                return std::nullopt; }, "ReadU16", [](ProcessMemory &self, uintptr_t addr) -> std::optional<uint16_t>
                                        {
                uint16_t v{};
                if (self.Read(addr, v)) return v;
                return std::nullopt; }, "ReadU32", [](ProcessMemory &self, uintptr_t addr) -> std::optional<uint32_t>
                                        {
                uint32_t v{};
                if (self.Read(addr, v)) return v;
                return std::nullopt; }, "ReadU64", [](ProcessMemory &self, uintptr_t addr) -> std::optional<uint64_t>
                                        {
                uint64_t v{};
                if (self.Read(addr, v)) return v;
                return std::nullopt; }, "ReadI8", [](ProcessMemory &self, uintptr_t addr) -> std::optional<int8_t>
                                        {
                int8_t v{};
                if (self.Read(addr, v)) return v;
                return std::nullopt; }, "ReadI16", [](ProcessMemory &self, uintptr_t addr) -> std::optional<int16_t>
                                        {
                int16_t v{};
                if (self.Read(addr, v)) return v;
                return std::nullopt; }, "ReadI32", [](ProcessMemory &self, uintptr_t addr) -> std::optional<int32_t>
                                        {
                int32_t v{};
                if (self.Read(addr, v)) return v;
                return std::nullopt; }, "ReadI64", [](ProcessMemory &self, uintptr_t addr) -> std::optional<int64_t>
                                        {
                int64_t v{};
                if (self.Read(addr, v)) return v;
                return std::nullopt; }, "ReadFloat", [](ProcessMemory &self, uintptr_t addr) -> std::optional<float>
                                        {
                float v{};
                if (self.Read(addr, v)) return v;
                return std::nullopt; }, "ReadDouble", [](ProcessMemory &self, uintptr_t addr) -> std::optional<double>
                                        {
                double v{};
                if (self.Read(addr, v)) return v;
                return std::nullopt; },

                                        "WriteU8", [](ProcessMemory &self, uintptr_t addr, uint8_t val)
                                        { return self.Write(addr, val); }, "WriteU16", [](ProcessMemory &self, uintptr_t addr, uint16_t val)
                                        { return self.Write(addr, val); }, "WriteU32", [](ProcessMemory &self, uintptr_t addr, uint32_t val)
                                        { return self.Write(addr, val); }, "WriteU64", [](ProcessMemory &self, uintptr_t addr, uint64_t val)
                                        { return self.Write(addr, val); }, "WriteI8", [](ProcessMemory &self, uintptr_t addr, int8_t val)
                                        { return self.Write(addr, val); }, "WriteI16", [](ProcessMemory &self, uintptr_t addr, int16_t val)
                                        { return self.Write(addr, val); }, "WriteI32", [](ProcessMemory &self, uintptr_t addr, int32_t val)
                                        { return self.Write(addr, val); }, "WriteI64", [](ProcessMemory &self, uintptr_t addr, int64_t val)
                                        { return self.Write(addr, val); }, "WriteFloat", [](ProcessMemory &self, uintptr_t addr, float val)
                                        { return self.Write(addr, val); }, "WriteDouble", [](ProcessMemory &self, uintptr_t addr, double val)
                                        { return self.Write(addr, val); },

                                        "GetModuleBase", &ProcessMemory::GetModuleBase, "PatternScan", &ProcessMemory::PatternScan, "GetLastErrorString", &ProcessMemory::GetLastErrorString);

        return mod;
    }
}

X_Y_LUA_MODULE_EXPORT void RegisterLuaModules(sol::state &, sol::table &modules)
{
    using X_Y::LuaModule::Declare;

    // ReadRaw / WriteRaw 的参数用到 buffer 模块注册的 Buffer 类型。
    Declare(modules, "processmemory", {"buffer"}, &X_Y::RegisterProcessMemoryApi);
}
