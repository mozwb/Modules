#include "Lua/LuaVM.h"
#include "Lua/LuaModule.h"
#include "IO/Files.h"
#include "IO/Stream.h"
#include "Memory/Memory.h"

namespace X_Y
{
    sol::table RegisterFilesApi(sol::state_view lua)
    {
        sol::table module = lua.create_table();

        // 1. 包装 FilesSystem 静态接口
        module["FileExists"] = &FilesSystem::FileExists;
        module["CurrentDirectory"] = &FilesSystem::CurrentDirectory;
        module["ReadFileBinary"] = &FilesSystem::ReadFileBinary;
        module["WriteFileBinary"] = &FilesSystem::WriteFileBinary;
        module["AppendFileBinary"] = &FilesSystem::AppendFileBinary;
        module["FindFile"] = &FilesSystem::FindFile;
        module["ExecutablePath"] = &FilesSystem::ExecutablePath;
        module["ExecutableDirectory"] = &FilesSystem::ExecutableDirectory;
#ifdef XY_PLATFORM_WINDOWS
        module["OpenFileDialog"] = &FilesSystem::OpenFileDialog;
        module["SaveFileDialog"] = &FilesSystem::SaveFileDialog;
#endif
        module["BuildTreeText"] = &BuildTreeText;

        // 2. 注册 XPath 用户类型
        module.new_usertype<XPath>("XPath", sol::constructors<XPath(), XPath(const File &), XPath(const std::string &)>(),

                                // 静态
                                "CurrentDirectory", &XPath::CurrentDirectory, "ExecutableDirectory", &XPath::ExecutableDirectory,

                                // 基础属性
                                "Path", [](const XPath &self)
                                { return self.Path().string(); }, "SetPath", &XPath::SetPath, "Empty", &XPath::Empty, "IsAbsolute", &XPath::IsAbsolute, "IsRelative", &XPath::IsRelative, "Exists", &XPath::Exists, "Remove", &XPath::Remove, "Rename", &XPath::Rename, "GetParent", &XPath::GetParent, "IsPathEqual", &XPath::IsPathEqual, "getName", &XPath::getName, "getRelativePath", &XPath::getRelativePath, "MatchName", &XPath::MatchName,

                                // 文件
                                "CreateFile", &XPath::CreateFile, "IsFile", &XPath::IsFile, "ReadBinary", &XPath::ReadBinary, "WriteBinary", &XPath::WriteBinary, "AppendBinary", &XPath::AppendBinary, "MatchExtension", &XPath::MatchExtension, "CopyTo", &XPath::CopyTo,

                                // 目录
                                "CreateDirectory", &XPath::CreateDirectory, "IsDirectory", &XPath::IsDirectory, "ListXPaths", &XPath::ListXPaths, "ListMatching", &XPath::ListMatching, "ListFiles", sol::overload(sol::resolve<std::vector<XPath>(bool) const>(&XPath::ListFiles), sol::resolve<std::vector<XPath>(int) const>(&XPath::ListFiles)), "ToTree", &XPath::ToTree, "RemoveAll", &XPath::RemoveAll, "CopyDirectoryTo", &XPath::CopyDirectoryTo,

                                // 运算符
                                sol::meta_function::division, &XPath::operator/, sol::meta_function::addition, &XPath::operator+);

        return module;
    }
    sol::table RegisterStreamApi(sol::state_view lua)
    {
        sol::table mod = lua.create_table();

        // -------- 枚举 StreamReadStatus --------
        sol::table status = lua.create_table();
        status["Data"] = StreamReadStatus::Data;
        status["EndOfStream"] = StreamReadStatus::EndOfStream;
        status["Error"] = StreamReadStatus::Error;
        mod["StreamReadStatus"] = status;

        // -------- StreamReadResult 辅助构造（可选）--------
        auto makeResult = [&lua](uint64_t bytes, StreamReadStatus st)
        {
            sol::table r = lua.create_table();
            r["BytesRead"] = bytes;
            r["Status"] = st;
            return r;
        };
        mod["MakeReadResult"] = makeResult;

        // -------- ReadStream 基类 --------
        mod.new_usertype<ReadStream>("ReadStream",
                                     "Read", &ReadStream::Read,
                                     "Seek", &ReadStream::Seek,
                                     "Tell", &ReadStream::Tell,
                                     "Size", &ReadStream::Size,
                                     "IsOpen", &ReadStream::IsOpen,
                                     "Close", &ReadStream::Close);

        // -------- WriteStream 基类 --------
        mod.new_usertype<WriteStream>("WriteStream",
                                      "Write", &WriteStream::Write,
                                      "Flush", &WriteStream::Flush,
                                      "IsOpen", &WriteStream::IsOpen,
                                      "Close", &WriteStream::Close);

        // -------- FileStream，同时继承两个 --------
        mod.new_usertype<FileStream>("FileStream",
                                     sol::constructors<FileStream(), FileStream(const std::filesystem::path &)>(),
                                     sol::base_classes, sol::bases<ReadStream, WriteStream>(),

                                     "Open", &FileStream::Open,
                                     "OpenWrite", &FileStream::OpenWrite,

                                     "Read", &FileStream::Read,
                                     "Write", &FileStream::Write,
                                     "Flush", &FileStream::Flush,
                                     "Seek", &FileStream::Seek,
                                     "Tell", &FileStream::Tell,
                                     "Size", &FileStream::Size,
                                     "IsOpen", &FileStream::IsOpen,
                                     "Close", &FileStream::Close);

        // -------- MemoryStream --------
        mod.new_usertype<MemoryStream>("MemoryStream",
                                       sol::constructors<MemoryStream(), MemoryStream(BufferView), MemoryStream(Buffer &)>(),
                                       sol::base_classes, sol::bases<ReadStream, WriteStream>(),

                                       "Open", &MemoryStream::Open,
                                       "OpenWrite", sol::overload(static_cast<void (MemoryStream::*)(Buffer &)>(&MemoryStream::OpenWrite), static_cast<void (MemoryStream::*)()>(&MemoryStream::OpenWrite)),

                                       "Read", &MemoryStream::Read,
                                       "Write", &MemoryStream::Write,
                                       "Flush", &MemoryStream::Flush,
                                       "Seek", &MemoryStream::Seek,
                                       "Tell", &MemoryStream::Tell,
                                       "Size", &MemoryStream::Size,
                                       "IsOpen", &MemoryStream::IsOpen,
                                       "Close", &MemoryStream::Close,

                                       "Data", &MemoryStream::Data);

        return mod;
    }
    sol::table RegisterBufferApi(sol::state_view lua)
    {
        sol::table mod = lua.create_table();

        // BufferView：只读视图
        mod.new_usertype<BufferView>("BufferView", sol::constructors<BufferView()>(), "Data", &BufferView::Data, "Size", &BufferView::Size, "Read", [](const BufferView &self, uint64_t offset) -> const uint8_t &
                                     { return self.Read<uint8_t>(offset); }, "toString", &BufferView::toString, sol::meta_function::index, [](const BufferView &self, uint64_t idx) -> std::uint8_t
                                     { return self[idx]; });

        // Buffer：拥有内存，支持分配、读写、转为字符串、生成视图
        mod.new_usertype<Buffer>("Buffer", sol::constructors<Buffer(), Buffer(uint64_t)>(),

                                 "Data", &Buffer::Data, "Size", &Buffer::Size, "Capacity", &Buffer::Capacity,

                                 "Reserve", &Buffer::Reserve, "Ensure", &Buffer::Ensure, "Allocate", &Buffer::Allocate, "Release", &Buffer::Release, "ZeroInitialize", &Buffer::ZeroInitialize,

                                 "Append", sol::overload(static_cast<void (Buffer::*)(const void *, uint64_t)>(&Buffer::Append), static_cast<void (Buffer::*)(const Buffer &)>(&Buffer::Overwrite)), "Overwrite", sol::overload(static_cast<void (Buffer::*)(const void *, uint64_t)>(&Buffer::Overwrite), static_cast<void (Buffer::*)(const Buffer &)>(&Buffer::Overwrite), static_cast<void (Buffer::*)(const char *)>(&Buffer::Overwrite)),

                                 "View", &Buffer::View, "Copy", &Buffer::Copy, "toString", &Buffer::toString,

                                 sol::meta_function::index, [](Buffer &self, uint64_t idx) -> std::uint8_t
                                 { return self[idx]; }, sol::meta_function::new_index, [](Buffer &self, uint64_t idx, uint8_t val)
                                 { self[idx] = val; });

        // 辅助：从 Lua 字符串快速构造 Buffer
        mod["BufferFromString"] = [&lua](std::string_view sv)
        {
            Buffer buf(sv.size());
            buf.Overwrite(sv.data(), sv.size());
            return buf;
        };

        return mod;
    }
}
X_Y_LUA_MODULE_EXPORT void
RegisterLuaModules(sol::state &lua, sol::table &warehouse)
{
    using X_Y::LuaModule::Declare;

    // 只登记工厂和依赖；第一次 import 时才按依赖顺序创建模块表和 usertype。
    Declare(warehouse, "buffer", {}, &X_Y::RegisterBufferApi);
    Declare(warehouse, "files", {"buffer"}, &X_Y::RegisterFilesApi);
    Declare(warehouse, "stream", {"buffer"}, &X_Y::RegisterStreamApi);
}
