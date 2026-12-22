#include "documents.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <schemacpp/error.hpp>
#include <schemacpp/json.hpp>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace docs {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view blanks{" \t"};

std::string_view trimmed(std::string_view text) {
  const auto first = text.find_first_not_of(blanks);
  if (first == std::string_view::npos) {
    return {};
  }
  return text.substr(first, text.find_last_not_of(blanks) - first + 1);
}

struct Fence {
  char mark{};
  std::size_t width{};
  bool bare{}; // Nothing follows the marks, so it can close a block.
};

// The ``` or ~~~ that opens or closes a code block. In a list it is indented, so any
// indentation counts. More backticks later in the line make it a code span in a text.
std::optional<Fence> fence_of(std::string_view line) {
  line = trimmed(line);
  if (!line.starts_with("```") && !line.starts_with("~~~")) {
    return std::nullopt;
  }
  const char mark = line.front();
  const auto width = std::min(line.find_first_not_of(mark), line.size());
  if (mark == '`' && line.substr(width).contains(mark)) {
    return std::nullopt;
  }
  return Fence{.mark = mark, .width = width, .bare = width == line.size()};
}

// The level of a `#` heading, or 0 for any other line.
std::size_t heading_level(const std::string_view line) {
  const auto indent = std::min(line.find_first_not_of(' '), line.size());
  const auto end = std::min(line.find_first_not_of('#', indent), line.size());
  const auto level = end - indent;
  const bool ends = end == line.size() || blanks.contains(line[end]);
  return indent <= 3 && level <= 6 && ends ? level : 0;
}

// The heading as written, without the marks before and after it.
std::string heading_text(std::string_view line, const std::size_t level) {
  line = trimmed(trimmed(line).substr(level));
  const auto last = line.find_last_not_of('#');
  if (last == std::string_view::npos) {
    return {};
  }
  return std::string{blanks.contains(line[last]) ? trimmed(line.substr(0, last))
                                                 : line};
}

// GitHub's anchor for a heading: lower case, hyphens for spaces, no punctuation and no
// link targets. An anchor is its own anchor, so this also accepts one already made.
std::string anchor_of(const std::string_view heading) {
  std::string anchor{};
  for (std::size_t at = 0; at < heading.size(); ++at) {
    const char byte = heading[at];
    if (heading.substr(at).starts_with("](")) {
      at = std::min(heading.find(')', at), heading.size());
    } else if (byte >= 'A' && byte <= 'Z') {
      anchor += static_cast<char>(byte - 'A' + 'a');
    } else if (byte == ' ') {
      anchor += '-';
    } else if ((byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9') ||
               byte == '-' || byte == '_' || static_cast<unsigned char>(byte) >= 0x80) {
      anchor += byte;
    }
  }
  return anchor;
}

std::vector<std::string> lines_of(std::string_view text) {
  if (text.starts_with("\xEF\xBB\xBF")) { // A byte order mark.
    text.remove_prefix(3);
  }
  std::vector<std::string> lines{};
  while (!text.empty()) {
    const auto end = std::min(text.find('\n'), text.size());
    auto line = text.substr(0, end);
    if (line.ends_with('\r')) {
      line.remove_suffix(1);
    }
    lines.emplace_back(line);
    text.remove_prefix(std::min(end + 1, text.size()));
  }
  return lines;
}

std::vector<Section> sections_of(const std::vector<std::string>& lines) {
  std::vector<Section> sections{};
  std::unordered_map<std::string, std::size_t> repeats{}; // By every anchor in use.
  std::optional<Fence> open{};
  for (std::size_t index = 0; index < lines.size(); ++index) {
    if (const auto fence = fence_of(lines[index])) {
      if (!open) {
        open = fence;
      } else if (fence->bare && fence->mark == open->mark &&
                 fence->width >= open->width) {
        open.reset();
      }
      continue;
    }
    const auto level = open ? 0 : heading_level(lines[index]);
    if (level == 0) {
      continue;
    }
    auto heading = heading_text(lines[index], level);
    auto anchor = anchor_of(heading);
    if (anchor.empty()) { // All punctuation. "" is the whole document.
      anchor = "section";
    }
    // A repeated heading gets -1, -2 and so on, as on GitHub, but for those in use.
    if (const auto same = repeats.find(anchor); same != repeats.end()) {
      const auto first = std::move(anchor);
      do {
        anchor = first + '-' + std::to_string(++repeats[first]);
      } while (repeats.contains(anchor));
    }
    repeats.emplace(anchor, 0);
    sections.push_back({.section = std::move(anchor),
                        .heading = std::move(heading),
                        .level = level,
                        .line = index + 1,
                        .lines = 0});
  }
  for (auto section = sections.begin(); section != sections.end(); ++section) {
    const auto next = std::ranges::find_if(
        std::next(section), sections.end(),
        [&](const Section& later) { return later.level <= section->level; });
    const auto end = next == sections.end() ? lines.size() + 1 : next->line;
    section->lines = end - section->line;
  }
  return sections;
}

// Tells a model what it could have meant, so that it need not ask for the whole list.
std::unexpected<schemacpp::Error> not_found(const std::string_view what,
                                            const std::string_view name,
                                            const std::vector<std::string>& similar) {
  constexpr std::size_t most = 5;
  auto message = "there is no " + std::string{what} + " \"" + std::string{name} + '"';
  for (std::size_t index = 0; index < std::min(similar.size(), most); ++index) {
    message += (index == 0 ? "; did you mean " : " or ") + similar[index];
  }
  return schemacpp::fail(std::move(message));
}

bool is_document(const fs::path& path) {
  const auto extension = path.extension();
  return extension == ".md" || extension == ".markdown";
}

} // namespace

std::string Document::title() const {
  return sections.empty() ? std::string{} : sections.front().heading;
}

schemacpp::Result<Section> Document::find(const std::string_view name) const {
  const auto anchor = anchor_of(name);
  const auto found = std::ranges::find(sections, anchor, &Section::section);
  if (found != sections.end()) {
    return *found;
  }
  std::vector<std::string> similar{};
  for (const auto& section : sections) {
    if (!anchor.empty() && section.section.contains(anchor)) {
      similar.push_back(section.section);
    }
  }
  return not_found("section", name, similar);
}

Document parse_markdown(std::string path, const std::string_view text) {
  Document document{.path = std::move(path), .lines = lines_of(text)};
  document.sections = sections_of(document.lines);
  return document;
}

schemacpp::Result<Folder> Folder::open(const fs::path& root,
                                       std::vector<std::string> skipped) {
  std::error_code error{};
  Folder folder{};
  folder.root_ = fs::canonical(root, error);
  folder.skipped_ = std::move(skipped);
  if (error || !fs::is_directory(folder.root_, error)) {
    return schemacpp::fail("not a folder: " + root.string());
  }
  return folder;
}

// The names of the documents: regular files alone, so no symbolic link, and nothing
// hidden.
std::vector<std::string> Folder::paths() const {
  std::vector<std::string> paths{};
  std::error_code error{};
  // The iterator does not follow a link to a directory unless it is asked to.
  fs::recursive_directory_iterator entry{
      root_, fs::directory_options::skip_permission_denied, error};
  for (; !error && entry != fs::recursive_directory_iterator{};
       entry.increment(error)) {
    const auto name = entry->path().filename().string();
    if (name.starts_with('.') || std::ranges::contains(skipped_, name)) {
      entry.disable_recursion_pending();
      continue;
    }
    std::error_code gone{};
    // symlink_status() describes the entry itself, not what a link points to.
    if (!fs::is_regular_file(entry->symlink_status(gone)) ||
        !is_document(entry->path())) {
      continue;
    }
    auto path = entry->path().lexically_relative(root_).generic_string();
    // JSON cannot hold any other name, so no client could ask for it.
    if (schemacpp::is_valid_utf8(path)) {
      paths.push_back(std::move(path));
    }
  }
  std::ranges::sort(paths);
  return paths;
}

schemacpp::Result<Document> Folder::load(const std::string& path) const {
  std::ifstream file{root_ / path, std::ios::binary};
  const std::string text{std::istreambuf_iterator<char>{file}, {}};
  if (!file) {
    return schemacpp::fail("the document \"" + path + "\" cannot be read");
  }
  if (!schemacpp::is_valid_utf8(text)) {
    return schemacpp::fail("the document \"" + path + "\" is not UTF-8 text");
  }
  return parse_markdown(path, text);
}

std::vector<Document> Folder::documents() const {
  std::vector<Document> documents{};
  for (const auto& path : paths()) {
    if (auto document = load(path)) {
      documents.push_back(*std::move(document));
    } else {
      std::cerr << "left out: " << document.error().message << '\n';
    }
  }
  return documents;
}

schemacpp::Result<Document> Folder::read(const std::string_view path) const {
  const auto known = paths();
  const auto found = std::ranges::find(known, path);
  if (found != known.end()) {
    return load(*found);
  }
  std::vector<std::string> similar{};
  std::ranges::copy_if(known, std::back_inserter(similar), [&](const fs::path& other) {
    return other.filename() == fs::path{path}.filename();
  });
  return not_found("document", path, similar);
}

} // namespace docs
