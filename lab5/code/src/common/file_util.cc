// Copyright 2026 R
#include "common/file_util.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <cstdio>
#include <string>

namespace ticketing {

#ifdef _WIN32
namespace {

std::wstring Widen(const std::string& text) {
  if (text.empty()) return std::wstring();
  const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                       static_cast<int>(text.size()),
                                       nullptr, 0);
  std::wstring wide(size, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                      &wide[0], size);
  return wide;
}

std::string Narrow(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                                       static_cast<int>(wide.size()),
                                       nullptr, 0, nullptr, nullptr);
  std::string text(size, '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                      &text[0], size, nullptr, nullptr);
  return text;
}

}  // namespace

bool ReadWholeFile(const std::string& path, std::string* content) {
  FILE* file = _wfopen(Widen(path).c_str(), L"rb");
  if (file == nullptr) return false;
  std::string result;
  char buffer[8192];
  size_t count = 0;
  while ((count = fread(buffer, 1, sizeof(buffer), file)) > 0) {
    result.append(buffer, count);
  }
  const bool ok = ferror(file) == 0;
  fclose(file);
  if (ok) *content = result;
  return ok;
}

bool WriteWholeFile(const std::string& path, const std::string& content) {
  const std::wstring target = Widen(path);
  const std::wstring temp = target + L".tmp";
  FILE* file = _wfopen(temp.c_str(), L"wb");
  if (file == nullptr) return false;
  const bool written =
      fwrite(content.data(), 1, content.size(), file) == content.size();
  const bool closed = fclose(file) == 0;
  if (!written || !closed) {
    _wremove(temp.c_str());
    return false;
  }
  return MoveFileExW(temp.c_str(), target.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

bool FileExists(const std::string& path) {
  const DWORD attributes = GetFileAttributesW(Widen(path).c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool RemoveFile(const std::string& path) {
  return DeleteFileW(Widen(path).c_str()) != 0;
}

std::string ExecutableDir() {
  wchar_t buffer[MAX_PATH];
  const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
  std::wstring path(buffer, length);
  const size_t slash = path.find_last_of(L"\\/");
  if (slash != std::wstring::npos) path.resize(slash);
  return Narrow(path);
}

#else  // Linux 等 POSIX 系统：路径本身就是 UTF-8，直接使用。

bool ReadWholeFile(const std::string& path, std::string* content) {
  FILE* file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) return false;
  std::string result;
  char buffer[8192];
  size_t count = 0;
  while ((count = std::fread(buffer, 1, sizeof(buffer), file)) > 0) {
    result.append(buffer, count);
  }
  const bool ok = std::ferror(file) == 0;
  std::fclose(file);
  if (ok) *content = result;
  return ok;
}

bool WriteWholeFile(const std::string& path, const std::string& content) {
  const std::string temp = path + ".tmp";
  FILE* file = std::fopen(temp.c_str(), "wb");
  if (file == nullptr) return false;
  // fsync 等内容真正写到磁盘，而不只是进入系统缓存。
  const bool written =
      std::fwrite(content.data(), 1, content.size(), file) == content.size() &&
      std::fflush(file) == 0 && fsync(fileno(file)) == 0;
  const bool closed = std::fclose(file) == 0;
  if (!written || !closed || std::rename(temp.c_str(), path.c_str()) != 0) {
    std::remove(temp.c_str());
    return false;
  }
  // 改名记录在目录里，目录也同步一次。文件内容此时已经落盘；
  // 有的文件系统不支持同步目录，所以这一步失败不算写入失败。
  const size_t slash = path.find_last_of('/');
  const std::string dir =
      slash == std::string::npos ? "." : path.substr(0, slash + 1);
  const int fd = open(dir.c_str(), O_RDONLY | O_DIRECTORY);
  if (fd >= 0) {
    fsync(fd);
    close(fd);
  }
  return true;
}

bool FileExists(const std::string& path) {
  struct stat info;
  return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
}

bool RemoveFile(const std::string& path) {
  return std::remove(path.c_str()) == 0;
}

std::string ExecutableDir() {
  char buffer[PATH_MAX];
  const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer));
  if (length <= 0) return ".";
  std::string path(buffer, static_cast<size_t>(length));
  const size_t slash = path.find_last_of('/');
  if (slash != std::string::npos) path.resize(slash);
  return path;
}

#endif  // _WIN32

}  // namespace ticketing
