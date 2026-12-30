#include "DocsData.h"
#include "PolluxPaths.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace docs {

namespace {

bool Exists(const std::string& path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

std::string BaseName(const std::string& path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string DirName(const std::string& path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

bool EndsWith(const std::string& text, const std::string& suffix)
{
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string StripExtension(const std::string& name)
{
    const size_t dot = name.find_last_of('.');
    return dot == std::string::npos ? name : name.substr(0, dot);
}

/** Collapse "." and ".." segments so a link such as ../scripts/build.md stays
 *  inside the tree without needing the file to exist yet. */
std::string Normalize(const std::string& path)
{
    std::vector<std::string> parts;
    std::string part;
    const bool absolute = !path.empty() && path[0] == '/';

    auto flush = [&parts, &part, absolute]() {
        if (part.empty() || part == ".") {
            part.clear();
            return;
        }
        if (part == "..") {
            if (!parts.empty() && parts.back() != "..") {
                parts.pop_back();
            } else if (!absolute) {
                parts.push_back("..");
            }
            part.clear();
            return;
        }
        parts.push_back(part);
        part.clear();
    };

    for (char c : path) {
        if (c == '/') {
            flush();
        } else {
            part += c;
        }
    }
    flush();

    std::string out = absolute ? "/" : "";
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i != 0) {
            out += "/";
        }
        out += parts[i];
    }
    return out.empty() ? std::string("/") : out;
}

std::vector<std::string> ListMarkdown(const std::string& directory)
{
    std::vector<std::string> names;
    DIR* dir = ::opendir(directory.c_str());
    if (dir == nullptr) {
        return names;
    }
    while (struct dirent* entry = ::readdir(dir)) {
        const std::string name = entry->d_name;
        if (name.empty() || name[0] == '.') {
            continue;
        }
        if (!EndsWith(name, ".md")) {
            continue;
        }
        names.push_back(name);
    }
    ::closedir(dir);
    std::sort(names.begin(), names.end());
    return names;
}

void AppendMarkdownRecursive(const std::string& directory,
                             const std::string& prefix,
                             std::vector<std::string>& out)
{
    std::vector<std::string> names;
    DIR* dir = ::opendir(directory.c_str());
    if (dir == nullptr) {
        return;
    }
    while (struct dirent* entry = ::readdir(dir)) {
        const std::string name = entry->d_name;
        if (name.empty() || name[0] == '.') {
            continue;
        }
        names.push_back(name);
    }
    ::closedir(dir);
    std::sort(names.begin(), names.end());
    for (const std::string& name : names) {
        const std::string path = directory + "/" + name;
        struct stat st;
        if (::stat(path.c_str(), &st) != 0) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            AppendMarkdownRecursive(path, prefix + name + "/", out);
        } else if (S_ISREG(st.st_mode) && EndsWith(name, ".md")) {
            out.push_back(prefix + name);
        }
    }
}

std::vector<std::string> ListMarkdownRecursive(const std::string& directory)
{
    std::vector<std::string> names;
    AppendMarkdownRecursive(directory, "", names);
    std::sort(names.begin(), names.end());
    return names;
}

}  // namespace

std::string Root()
{
    const char* override = std::getenv("POLLUXOS_ROOT");
    if (override != nullptr && override[0] != '\0') {
        return override;
    }
    const std::string exeDir = PolluxExecutableDir();
    if (!exeDir.empty()) {
        const std::string installed = exeDir + "/../share/doc/polluxos";
        if (::access((installed + "/docs").c_str(), R_OK) == 0) {
            return installed;
        }
    }
    if (::access("/usr/local/share/doc/polluxos/docs", R_OK) == 0) {
        return "/usr/local/share/doc/polluxos";
    }
    if (::access("docs/Summary.md", R_OK) == 0) {
        return ".";
    }
    return "/usr/local/share/doc/polluxos";
}

bool ReadFile(const std::string& path, std::string& out, std::string& error)
{
    std::ifstream stream(path, std::ios::in | std::ios::binary);
    if (!stream) {
        error = "无法读取 " + path;
        return false;
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    out = buffer.str();
    if (out.empty()) {
        error = "文件是空的：" + path;
        return false;
    }
    return true;
}

std::string TitleOf(const std::string& path)
{
    std::ifstream stream(path, std::ios::in | std::ios::binary);
    if (stream) {
        std::string line;
        while (std::getline(stream, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.size() > 2 && line[0] == '#' && line[1] == ' ') {
                return line.substr(2);
            }
        }
    }
    return StripExtension(BaseName(path));
}

std::string DisplayPath(const std::string& path)
{
    const std::string root = Root();
    if (!root.empty() && path.compare(0, root.size(), root) == 0) {
        return "~" + path.substr(root.size());
    }
    const char* home = std::getenv("HOME");
    if (home != nullptr) {
        const std::string homePrefix = home;
        if (!homePrefix.empty() &&
            path.compare(0, homePrefix.size(), homePrefix) == 0) {
            return "~" + path.substr(homePrefix.size());
        }
    }
    return path;
}

std::vector<DocEntry> Catalog()
{
    std::vector<DocEntry> entries;
    const std::string root = Root();

    struct Named
    {
        const char* file;
        const char* title;
    };
    const Named repositoryDocs[] = {
        { "README.md", "PolluxOS 简介" },
        { "CHANGELOG.md", "变更记录" },
        { "CONTRIBUTING.md", "参与贡献" },
        { "SECURITY.md", "安全策略" },
    };
    for (const Named& doc : repositoryDocs) {
        const std::string path = root + "/" + doc.file;
        if (Exists(path)) {
            entries.push_back({ "PolluxOS", doc.title, path });
        }
    }

    const std::string manual = root + "/docs";
    for (const std::string& name : ListMarkdown(manual)) {
        const std::string path = manual + "/" + name;
        entries.push_back({ "PolluxOS", TitleOf(path), path });
    }

    const std::string duiRoot = root + "/dui";
    const std::string overview = duiRoot + "/README.md";
    if (Exists(overview)) {
        entries.push_back({ "dui 手册", "dui 总览", overview });
    }

    for (const std::string& name : ListMarkdownRecursive(duiRoot + "/docs")) {
        const std::string path = duiRoot + "/docs/" + name;
        entries.push_back({ "dui 手册", TitleOf(path), path });
    }
    return entries;
}

bool IsWebUrl(const std::string& href)
{
    return href.compare(0, 5, "http:") == 0 ||
           href.compare(0, 6, "https:") == 0 ||
           href.compare(0, 7, "mailto:") == 0;
}

std::string ResolveLink(const std::string& currentFile, const std::string& href)
{
    std::string target = href;
    while (!target.empty() && (target.front() == ' ' || target.front() == '\t')) {
        target.erase(0, 1);
    }
    while (!target.empty() && (target.back() == ' ' || target.back() == '\t')) {
        target.pop_back();
    }
    if (target.empty() || target[0] == '#' || IsWebUrl(target)) {
        return "";
    }

    const size_t anchor = target.find('#');
    if (anchor != std::string::npos) {
        target.erase(anchor);
    }
    if (target.empty()) {
        return "";
    }

    const std::string resolved =
        (!target.empty() && target[0] == '/') ? target : DirName(currentFile) + "/" + target;
    const std::string normalized = Normalize(resolved);

    struct stat st;
    if (::stat(normalized.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
        return "";
    }
    return normalized;
}

}  // namespace docs
