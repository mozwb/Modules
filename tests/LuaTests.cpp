#include "Lua/LuaVM.h"

#include <cstdlib>
#include <iostream>
#include <string>

namespace
{
    void Require(bool condition, const char *message)
    {
        if (!condition)
        {
            std::cerr << "Lua test failed: " << message << '\n';
            std::exit(EXIT_FAILURE);
        }
    }

    struct Point
    {
        int x = 0;
        int y = 0;
    };
}

int main()
{
    X_Y::LuaVM vm;
    std::string error;

    Require(vm.RunString("print('hello from sol2 + Lua')", error),
            "Lua standard print should work");

    vm.SetFunction("xy_add", [](int left, int right)
    {
        return left + right;
    });
    Require(vm.RunString("assert(xy_add(20, 22) == 42)", error),
            "registered C++ lambda should be callable from Lua");

    vm.State().new_usertype<Point>("Point",
        "x", &Point::x,
        "y", &Point::y);
    Require(vm.RunString(
                "local p = Point.new(); p.x = 3; p.y = 4; assert(p.x + p.y == 7)",
                error),
            "sol2 should expose a C++ usertype");

    Require(!vm.RunString("this is not valid lua", error),
            "invalid Lua should report failure");
    Require(!error.empty(), "invalid Lua should produce an error message");

    Require(vm.RunString("print('after error')", error),
            "Lua VM should still work after a script error");

    return 0;
}
