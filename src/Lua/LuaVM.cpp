#include "Lua/LuaVM.h"

#include <exception>
#include <string>

namespace X_Y
{
    LuaVM::LuaVM()
    {
        // sol::state 本身不会自动打开标准库；不打开的话 print 等基础函数不存在。
        m_State.open_libraries();
    }

    bool LuaVM::RunString(std::string_view code, std::string &error)
    {
        try
        {
            const sol::protected_function_result result =
                m_State.safe_script(code, sol::script_pass_on_error);
            if (!result.valid())
            {
                const sol::error failure = result;
                error = failure.what();
                return false;
            }
            return true;
        }
        catch (const std::exception &exception)
        {
            error = exception.what();
            return false;
        }
    }

    bool LuaVM::RunFile(const std::string &path, std::string &error)
    {
        try
        {
            const sol::protected_function_result result =
                m_State.safe_script_file(path, sol::script_pass_on_error);
            if (!result.valid())
            {
                const sol::error failure = result;
                error = failure.what();
                return false;
            }
            return true;
        }
        catch (const std::exception &exception)
        {
            error = exception.what();
            return false;
        }
    }
}
