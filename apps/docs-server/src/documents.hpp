#pragma once

#include <cstddef>
#include <filesystem>
#include <schemacpp/error.hpp>
#include <string>
#include <string_view>
#include <vector>

/// The Markdown files below one folder. Plain C++23: nothing here knows about JSON,
/// tools or MCP.
namespace docs {

/// A heading and everything up to the next one of the same or a higher level.
struct Section {
  /// The anchor that GitHub gives the heading, unique in its document.
  std::string section;
  std::string heading;
  std::size_t level;
  /// Where the heading is. The first line is 1.
  std::size_t line;
  /// How many lines it has, with its heading and subsections.
  std::size_t lines;
};

struct Document {
  /// Relative to the folder, with forward slashes.
  std::string path{};
  std::vector<std::string> lines{};
  std::vector<Section> sections{};

  /// The first heading, or an empty string.
  [[nodiscard]] std::string title() const;
  /// Finds a section by its anchor or by its heading.
  [[nodiscard]] schemacpp::Result<Section> find(std::string_view name) const;
};

/// Splits Markdown into lines and sections.
[[nodiscard]] Document parse_markdown(std::string path, std::string_view text);

class Folder {
public:
  /// Leaves out every file and directory whose name is in `skipped`.
  [[nodiscard]] static schemacpp::Result<Folder> open(const std::filesystem::path& root,
                                                      std::vector<std::string> skipped);

  /// The last part of its path.
  [[nodiscard]] std::string name() const { return root_.filename().string(); }

  /// Every document, sorted by path. One that cannot be read goes to the log instead.
  [[nodiscard]] std::vector<Document> documents() const;

  /// Reads one document. `path` only selects one of those that the folder holds, so it
  /// cannot reach any other file.
  [[nodiscard]] schemacpp::Result<Document> read(std::string_view path) const;

private:
  [[nodiscard]] std::vector<std::string> paths() const;
  [[nodiscard]] schemacpp::Result<Document> load(const std::string& path) const;

  std::filesystem::path root_{};
  std::vector<std::string> skipped_{};
};

} // namespace docs
