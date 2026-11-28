#pragma once

// Where the documents the browser lists actually live, and the handful of
// path operations it needs.  Kept apart from the window so the catalog can be
// read (and tested) without starting dui.

#include <string>
#include <vector>

namespace docs {

struct DocEntry
{
    std::string section;   // sidebar heading, e.g. "PolluxOS"
    std::string title;     // shown in the sidebar and the window header
    std::string path;      // absolute path on disk
};

/** Root of the checkout the desktop was built from.  POLLUXOS_ROOT wins, so
 *  the window still finds the documents on an image or a test host where the
 *  tree lives somewhere else. */
std::string Root();

/** The documents offered at startup: this repository's own notes first, then
 *  every page of the dui manual that is present on disk. */
std::vector<DocEntry> Catalog();

/** Read a whole file.  Returns false and fills `error` when it cannot. */
bool ReadFile(const std::string& path, std::string& out, std::string& error);

/** First "# heading" in the file, or the file name without its extension. */
std::string TitleOf(const std::string& path);

/** Path with $HOME shortened to "~", for the address line. */
std::string DisplayPath(const std::string& path);

/** Resolve a link found in `currentFile` to a path on disk.  Handles relative
 *  targets, ../ segments and #anchors; returns "" when the link cannot name a
 *  local file (http:, mailto:, ...) or the result does not exist. */
std::string ResolveLink(const std::string& currentFile, const std::string& href);

/** True for something a web browser, not this window, should open. */
bool IsWebUrl(const std::string& href);

}  // namespace docs
