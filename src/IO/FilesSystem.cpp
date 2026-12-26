#include "IO/Files.h"
#include <Decoder/Decoder.h>
#include <fstream>
#include <algorithm>
#include <functional>
#include <map>
#include <regex>
#include <filesystem>
#ifdef XY_PLATFORM_WINDOWS
#include <Windows.h>
#include <commdlg.h>
// Windows.h 把 CreateFile 定义成宏，会破坏 XPath::CreateFile 这个成员函数名
#undef CreateFile
#endif
namespace X_Y
{
	namespace
	{
		X_Y::File QueryExecutablePath()
		{
#if defined(XY_PLATFORM_WINDOWS)
			std::array<wchar_t, 32768> buffer{};
			const DWORD size = ::GetModuleFileNameW(
				nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
			if (size == 0 || size >= buffer.size())
				return {};
			return X_Y::File(std::wstring_view(buffer.data(), size));
#elif defined(__linux__)
			std::error_code ec;
			X_Y::File self = std::filesystem::read_symlink("/proc/self/exe", ec);
			return ec ? X_Y::File{} : self;
#else
			return {}; // 其他平台暂不支持，调用方按空路径处理
#endif
		}
	}

	X_Y::File X_Y::FilesSystem::ExecutablePath()
	{
		return QueryExecutablePath();
	}

	X_Y::File X_Y::FilesSystem::ExecutableDirectory()
	{
		const File self = QueryExecutablePath();
		return self.empty() ? File{} : self.parent_path();
	}
#ifdef XY_PLATFORM_WINDOWS

	std::optional<std::wstring> FilesSystem::OpenFileDialog(const char *filter)
	{
		OPENFILENAMEA ofn = {};
		CHAR szFile[260] = {};
		CHAR currentDir[256] = {};

		ofn.lStructSize = sizeof(OPENFILENAMEA);
		ofn.hwndOwner = nullptr;
		ofn.lpstrFile = szFile;
		ofn.nMaxFile = sizeof(szFile);
		ofn.lpstrFilter = filter;
		ofn.nFilterIndex = 1;
		ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

		if (GetCurrentDirectoryA(256, currentDir))
			ofn.lpstrInitialDir = currentDir;

		if (!GetOpenFileNameA(&ofn))
		{
			// 用户点取消 / 对话框出错
			return std::nullopt;
		}

		// szFile 是 GBK char*，转换为wstring
		return Decoder::Decode(
			Decode::GBKText{ofn.lpstrFile},
			Decode::ToUTF16{});
	}

	std::optional<std::wstring> FilesSystem::SaveFileDialog(const char *filter)
	{
		OPENFILENAMEA ofn = {};
		CHAR szFile[260] = {};
		CHAR currentDir[256] = {};

		ofn.lStructSize = sizeof(OPENFILENAMEA);
		ofn.hwndOwner = nullptr;
		ofn.lpstrFile = szFile;
		ofn.nMaxFile = sizeof(szFile);
		ofn.lpstrFilter = filter;
		ofn.nFilterIndex = 1;
		ofn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
		ofn.lpstrDefExt = strchr(filter, '\0') + 1;

		if (GetCurrentDirectoryA(256, currentDir))
			ofn.lpstrInitialDir = currentDir;

		if (!GetSaveFileNameA(&ofn))
		{
			return std::nullopt;
		}

		return Decoder::Decode(
			Decode::GBKText{ofn.lpstrFile},
			Decode::ToUTF16{});
	}

#endif

}
