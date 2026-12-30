// Standalone tests for the whiteboard document format.  The canvas is a dui
// control and needs a window; this half deliberately has no UI or dui
// dependency, so it can be compiled and run on a build host:
//
//   c++ -std=c++20 -Iuserland/polluxdesk/whiteboard \
//       userland/polluxdesk/whiteboard/tests/WhiteboardDocumentTest.cpp \
//       userland/polluxdesk/whiteboard/WhiteboardDocument.cpp \
//       -o /tmp/whiteboard_document_test
//   /tmp/whiteboard_document_test

#include "WhiteboardDocument.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace
{

int g_failures = 0;

void Check(bool condition, const char* what)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

void WriteFile(const std::string& path, const std::string& text)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
}

whiteboard::Point At(float x, float y)
{
    return whiteboard::Point{ x, y };
}

}  // namespace

int main()
{
    using namespace whiteboard;

    uint32_t color = 0;
    Check(ParseColor("#FF3B30", color), "parse six-digit colour");
    Check(color == 0xFFFF3B30, "six-digit colour gets opaque alpha");
    Check(ParseColor("#801D1D1F", color), "parse eight-digit colour");
    Check(color == 0x801D1D1F, "eight-digit colour kept");
    Check(!ParseColor("#12345", color), "reject short colour");
    Check(!ParseColor("#GGGGGG", color), "reject non-hex colour");

    const std::string base =
        "/tmp/polluxdesk-whiteboard-test-" + std::to_string(::getpid());
    const std::string path = base + ".wbd";
    const std::string absent = base + "-absent.wbd";

    std::vector<Stroke> strokes;
    std::string error;
    Check(Load(absent, strokes, error) == LoadStatus::NotFound,
          "missing board is not an error");
    Check(strokes.empty(), "missing board leaves no strokes");

    std::vector<Stroke> saved;
    Stroke pen;
    pen.tool = Tool::Pen;
    pen.color = 0xFFFF3B30;
    pen.width = 4.5f;
    pen.points = { At(1.5f, 2.5f), At(10.0f, 20.0f), At(11.0f, 21.0f) };
    saved.push_back(pen);

    Stroke eraser;
    eraser.tool = Tool::Eraser;
    eraser.color = 0xFFFFFFFF;
    eraser.width = 18.0f;
    eraser.points = { At(5.0f, 5.0f) };
    saved.push_back(eraser);

    Check(Save(path, saved, error), "save board");
    Check(error.empty(), "save leaves no error");

    std::vector<Stroke> loaded;
    Check(Load(path, loaded, error) == LoadStatus::Ok, "load saved board");
    Check(error.empty(), "load leaves no error");
    Check(loaded.size() == 2, "load returns both strokes");
    Check(loaded.size() == 2 && loaded[0].tool == Tool::Pen,
          "pen tool survives");
    Check(loaded.size() == 2 && loaded[0].color == 0xFFFF3B30,
          "colour survives");
    Check(loaded.size() == 2 && loaded[0].width == 4.5f,
          "width survives");
    Check(loaded.size() == 2 && loaded[0].points.size() == 3,
          "point count survives");
    Check(loaded.size() == 2 && loaded[0].points[1].x == 10.0f &&
              loaded[0].points[1].y == 20.0f,
          "point coordinates survive");
    Check(loaded.size() == 2 && loaded[1].tool == Tool::Eraser &&
              loaded[1].points.size() == 1,
          "single-point eraser survives");

    WriteFile(path, "not a board\n");
    Check(Load(path, loaded, error) == LoadStatus::Invalid,
          "bad magic is rejected");
    Check(!error.empty(), "bad magic explains itself");
    Check(loaded.empty(), "rejected file yields no strokes");

    WriteFile(path, "polluxdesk-whiteboard 1\n"
                    "stroke pen #FF0000 4.00 2 1,2\n");
    Check(Load(path, loaded, error) == LoadStatus::Invalid,
          "short point list is rejected");

    WriteFile(path, "polluxdesk-whiteboard 1\n"
                    "stroke pen #FF0000 4.00 1 1,2 3,4\n");
    Check(Load(path, loaded, error) == LoadStatus::Invalid,
          "extra point is rejected");

    WriteFile(path, "polluxdesk-whiteboard 1\n"
                    "stroke pencil #FF0000 4.00 1 1,2\n");
    Check(Load(path, loaded, error) == LoadStatus::Invalid,
          "unknown tool is rejected");

    WriteFile(path, "polluxdesk-whiteboard 1\n"
                    "stroke pen #FF0000 4.00 1 1,not-a-number\n");
    Check(Load(path, loaded, error) == LoadStatus::Invalid,
          "malformed coordinate is rejected");

    Check(!Save(base + "/missing/board.wbd", saved, error),
          "save into a missing directory fails");
    Check(!error.empty(), "failed save explains itself");

    std::remove(path.c_str());
    std::remove(absent.c_str());
    std::remove((base + ".wbd.tmp").c_str());

    if (g_failures == 0) {
        std::puts("whiteboard document tests passed");
        return 0;
    }
    std::fprintf(stderr, "%d whiteboard document test(s) failed\n",
                 g_failures);
    return 1;
}
