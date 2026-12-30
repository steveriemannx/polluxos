#include "WhiteboardDocument.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <utility>
#include <unistd.h>

namespace whiteboard
{

namespace
{

constexpr const char* kMagic = "polluxdesk-whiteboard 1";

// A generous upper bound that still keeps a corrupted file from asking for
// gigabytes: a full board with hundreds of long strokes is well under this.
constexpr size_t kMaxFileBytes = 64 * 1024 * 1024;
constexpr size_t kMaxStrokes = 20000;
constexpr size_t kMaxPointsPerStroke = 200000;
constexpr size_t kMaxTotalPoints = 4000000;
constexpr float kMaxCoordinate = 1000000.0f;
constexpr float kMaxWidth = 256.0f;

std::string Trim(const std::string& text)
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end &&
           (text[begin] == ' ' || text[begin] == '\t' ||
            text[begin] == '\r' || text[begin] == '\n')) {
        ++begin;
    }
    while (end > begin &&
           (text[end - 1] == ' ' || text[end - 1] == '\t' ||
            text[end - 1] == '\r' || text[end - 1] == '\n')) {
        --end;
    }
    return text.substr(begin, end - begin);
}

bool IsHex(const std::string& text)
{
    for (char ch : text) {
        const bool digit = ch >= '0' && ch <= '9';
        const bool lower = ch >= 'a' && ch <= 'f';
        const bool upper = ch >= 'A' && ch <= 'F';
        if (!digit && !lower && !upper) {
            return false;
        }
    }
    return !text.empty();
}

bool ParseFloatToken(const std::string& token, float& value)
{
    if (token.empty()) {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    const float parsed = std::strtof(token.c_str(), &end);
    if (end == token.c_str() || *end != '\0' || errno == ERANGE ||
        !std::isfinite(parsed)) {
        return false;
    }
    value = parsed;
    return true;
}

bool ParseCountToken(const std::string& token, size_t& value)
{
    if (token.empty() || token[0] == '-') {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    const unsigned long long parsed = std::strtoull(token.c_str(), &end, 10);
    if (end == token.c_str() || *end != '\0' || errno == ERANGE) {
        return false;
    }
    value = static_cast<size_t>(parsed);
    return parsed <= static_cast<unsigned long long>(value);
}

bool ParsePointToken(const std::string& token, Point& point)
{
    const size_t comma = token.find(',');
    if (comma == std::string::npos || comma == 0 ||
        comma + 1 >= token.size() ||
        token.find(',', comma + 1) != std::string::npos) {
        return false;
    }
    float x = 0.0f;
    float y = 0.0f;
    if (!ParseFloatToken(token.substr(0, comma), x) ||
        !ParseFloatToken(token.substr(comma + 1), y)) {
        return false;
    }
    if (std::fabs(x) > kMaxCoordinate || std::fabs(y) > kMaxCoordinate) {
        return false;
    }
    point.x = x;
    point.y = y;
    return true;
}

std::string ErrorText(const std::string& action, const std::string& path)
{
    return action + " " + path + ": " + std::strerror(errno);
}

}  // namespace

bool ParseColor(const std::string& text, uint32_t& argb)
{
    if (text.empty() || text[0] != '#') {
        return false;
    }
    const std::string hex = text.substr(1);
    if ((hex.size() != 6 && hex.size() != 8) || !IsHex(hex)) {
        return false;
    }
    const std::string full = hex.size() == 6 ? "FF" + hex : hex;
    char* end = nullptr;
    const unsigned long value = std::strtoul(full.c_str(), &end, 16);
    if (end == full.c_str() || *end != '\0' || value > 0xFFFFFFFFUL) {
        return false;
    }
    argb = static_cast<uint32_t>(value);
    return true;
}

std::string ColorString(uint32_t argb)
{
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "#%08X", argb);
    return std::string(buffer);
}

LoadStatus Load(const std::string& path, std::vector<Stroke>& strokes,
                std::string& error)
{
    strokes.clear();
    error.clear();

    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        if (errno == ENOENT || errno == ENOTDIR) {
            return LoadStatus::NotFound;
        }
        error = ErrorText("无法打开", path);
        return LoadStatus::Invalid;
    }

    std::string data;
    char buffer[65536];
    for (;;) {
        const size_t count = std::fread(buffer, 1, sizeof(buffer), file);
        if (count > 0) {
            if (data.size() + count > kMaxFileBytes) {
                std::fclose(file);
                error = "白板存档过大，已拒绝读取";
                return LoadStatus::Invalid;
            }
            data.append(buffer, count);
        }
        if (count < sizeof(buffer)) {
            if (std::ferror(file)) {
                std::fclose(file);
                error = "读取白板存档时出错";
                return LoadStatus::Invalid;
            }
            break;
        }
    }
    std::fclose(file);

    std::istringstream input(data);
    std::string line;
    if (!std::getline(input, line) || Trim(line) != kMagic) {
        error = "白板存档格式无法识别";
        return LoadStatus::Invalid;
    }

    std::vector<Stroke> parsed;
    size_t totalPoints = 0;
    while (std::getline(input, line)) {
        line = Trim(line);
        if (line.empty()) {
            continue;
        }
        if (parsed.size() >= kMaxStrokes) {
            error = "白板存档包含的笔画过多";
            return LoadStatus::Invalid;
        }

        std::istringstream fields(line);
        std::string tag;
        std::string toolText;
        std::string colorText;
        std::string widthToken;
        std::string countToken;
        if (!(fields >> tag >> toolText >> colorText >> widthToken >>
              countToken) ||
            tag != "stroke") {
            error = "白板存档中的笔画记录不完整";
            return LoadStatus::Invalid;
        }

        Stroke stroke;
        if (toolText == "pen") {
            stroke.tool = Tool::Pen;
        } else if (toolText == "eraser") {
            stroke.tool = Tool::Eraser;
        } else {
            error = "白板存档包含未知的工具";
            return LoadStatus::Invalid;
        }
        if (!ParseColor(colorText, stroke.color)) {
            error = "白板存档包含无效的颜色";
            return LoadStatus::Invalid;
        }
        if (!ParseFloatToken(widthToken, stroke.width) ||
            stroke.width <= 0.0f || stroke.width > kMaxWidth) {
            error = "白板存档包含无效的笔画宽度";
            return LoadStatus::Invalid;
        }

        size_t pointCount = 0;
        if (!ParseCountToken(countToken, pointCount) || pointCount == 0 ||
            pointCount > kMaxPointsPerStroke ||
            totalPoints + pointCount > kMaxTotalPoints) {
            error = "白板存档中的笔画点数无效";
            return LoadStatus::Invalid;
        }

        stroke.points.reserve(pointCount);
        for (size_t i = 0; i < pointCount; ++i) {
            std::string pointToken;
            if (!(fields >> pointToken)) {
                error = "白板存档中的笔画点数不足";
                return LoadStatus::Invalid;
            }
            Point point;
            if (!ParsePointToken(pointToken, point)) {
                error = "白板存档包含无效的坐标";
                return LoadStatus::Invalid;
            }
            stroke.points.push_back(point);
        }
        std::string extra;
        if (fields >> extra) {
            error = "白板存档中的笔画点数与记录不符";
            return LoadStatus::Invalid;
        }
        totalPoints += pointCount;
        parsed.push_back(std::move(stroke));
    }

    strokes = std::move(parsed);
    return LoadStatus::Ok;
}

bool Save(const std::string& path, const std::vector<Stroke>& strokes,
          std::string& error)
{
    error.clear();
    if (path.empty()) {
        error = "白板存档路径为空";
        return false;
    }
    if (strokes.size() > kMaxStrokes) {
        error = "白板笔画过多，无法保存";
        return false;
    }

    const std::string temporary = path + ".tmp";
    FILE* file = std::fopen(temporary.c_str(), "wb");
    if (file == nullptr) {
        error = ErrorText("无法写入", temporary);
        return false;
    }

    bool ok = std::fprintf(file, "%s\n", kMagic) >= 0;
    for (const Stroke& stroke : strokes) {
        if (stroke.points.empty() ||
            stroke.points.size() > kMaxPointsPerStroke ||
            !std::isfinite(stroke.width) || stroke.width <= 0.0f ||
            stroke.width > kMaxWidth) {
            ok = false;
            break;
        }
        const char* tool = stroke.tool == Tool::Eraser ? "eraser" : "pen";
        if (std::fprintf(file, "stroke %s %s %.2f %zu", tool,
                         ColorString(stroke.color).c_str(),
                         static_cast<double>(stroke.width),
                         stroke.points.size()) < 0) {
            ok = false;
            break;
        }
        for (const Point& point : stroke.points) {
            if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
                std::fabs(point.x) > kMaxCoordinate ||
                std::fabs(point.y) > kMaxCoordinate ||
                std::fprintf(file, " %.2f,%.2f",
                             static_cast<double>(point.x),
                             static_cast<double>(point.y)) < 0) {
                ok = false;
                break;
            }
        }
        if (!ok || std::fputc('\n', file) == EOF) {
            ok = false;
            break;
        }
    }
    if (ok && std::fflush(file) != 0) {
        ok = false;
    }
    if (ok && ::fsync(fileno(file)) != 0) {
        ok = false;
    }
    if (std::fclose(file) != 0) {
        ok = false;
    }
    if (!ok) {
        std::remove(temporary.c_str());
        error = "写入白板存档失败";
        return false;
    }
    if (std::rename(temporary.c_str(), path.c_str()) != 0) {
        error = ErrorText("无法替换", path);
        std::remove(temporary.c_str());
        return false;
    }
    return true;
}

}  // namespace whiteboard
