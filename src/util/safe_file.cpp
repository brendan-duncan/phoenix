#include "safe_file.h"

#include <cstdio>
#include <filesystem>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace fla {

namespace fs = std::filesystem;

std::string samePath(const std::string& path)
{
    std::error_code error;
    const fs::path full = fs::weakly_canonical(fs::u8path(path), error);
    return error ? path : full.u8string();
}

bool commitFile(const std::string& path)
{
    std::FILE* file = nullptr;
#ifdef _WIN32
    if (_wfopen_s(&file, fs::u8path(path).c_str(), L"r+b") != 0)
        file = nullptr;
#else
    file = std::fopen(path.c_str(), "r+b");
#endif
    if (!file)
        return false;
#ifdef _WIN32
    const bool ok = _commit(_fileno(file)) == 0;
#else
    const bool ok = fsync(fileno(file)) == 0;
#endif
    return std::fclose(file) == 0 && ok;
}

bool replaceFile(const std::string& from, const std::string& to, std::string& error)
{
    std::error_code code;
    fs::rename(fs::u8path(from), fs::u8path(to), code);
    if (!code)
        return true;
    error = "Could not replace " + to + ": " + code.message();
    fs::remove(fs::u8path(from), code);
    return false;
}

} // namespace fla
