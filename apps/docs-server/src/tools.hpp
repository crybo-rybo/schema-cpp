#pragma once

#include "documents.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// The tools that a model gets, with what they take and return.
namespace docs {

using namespace schemacpp::annotations;

struct ListedDocument {
  std::string path;
  std::string title;
  std::size_t lines;
};

enum class Match : std::uint8_t {
  words,
  phrase,
};

inline void trim(std::string& text) {
  constexpr std::string_view blanks{" \t\r\n"};
  const auto first = text.find_first_not_of(blanks);
  if (first == std::string::npos) {
    text.clear();
    return;
  }
  text = text.substr(first, text.find_last_not_of(blanks) - first + 1);
}

// clang-format does not know annotations, and tears them from what they annotate.
// clang-format off

struct ListRequest {
  [[= description{"Lists only what is below this folder. Null for everything"}]]
  std::optional<std::string> folder{};
};

struct OutlineRequest {
  [[= description{"Path of the document, as list_documents gives it"}]]
  std::string document;

  [[= description{"Leaves out headings below this level"},
    = range{.min = 1, .max = 6}]]
  std::size_t max_level{3};
};

struct SearchRequest {
  [[= description{"What to look for. Capital letters make no difference"},
    = normalize<&trim>, = length{.min = 1}]]
  std::string query;

  [[= description{"Path of the one document to search. Null for all documents"}]]
  std::optional<std::string> document{};

  [[= description{"words: a section must have every word, in its heading or in "
                  "its text above the first subsection. "
                  "phrase: a line must have the query as it is written"}]]
  Match match{Match::words};

  [[= description{"How many sections to return"}, = range{.min = 1, .max = 50}]]
  std::size_t limit{10};
};

struct Hit {
  std::string document;
  [[= description{"For read_document. Empty above the first heading"}]]
  std::string section;
  std::string heading;
  [[= description{"The line that matches best"}]]
  std::size_t line;
  std::string text;
  std::size_t matching_lines;
};

struct SearchResult {
  [[= description{"The best match is first"}]]
  std::vector<Hit> hits;
  [[= description{"How many sections match, returned or not"}]]
  std::size_t total;
};

struct ReadRequest {
  [[= description{"Path of the document, as list_documents gives it"}]]
  std::string document;

  [[= description{"Section to read, with its subsections: its anchor or its heading. "
                  "Null for the whole document"}]]
  std::optional<std::string> section{};

  [[= description{"Line of the document to start from. Null for the first"},
    = range{.min = 1}]]
  std::optional<std::size_t> from_line{};

  [[= range{.min = 1, .max = 1000}]]
  std::size_t max_lines{200};
};

class Tools {
public:
  explicit Tools(Folder folder) : folder_{std::move(folder)} {}

  [[= schemacpp::tool{
      "List the documents, with the title and the number of lines of each"}]]
  schemacpp::Result<std::vector<ListedDocument>>
  list_documents(ListRequest request) const;

  [[= schemacpp::tool{
      "List the sections of a document, with the line and length of each"}]]
  schemacpp::Result<std::vector<Section>>
  outline_document(OutlineRequest request) const;

  [[= schemacpp::tool{"Find the sections of the documents that contain some words"}]]
  schemacpp::Result<SearchResult> search_documents(SearchRequest request) const;

  [[= schemacpp::tool{
      "Read a section of a document, or some of its lines, as Markdown"}]]
  schemacpp::Result<std::string> read_document(ReadRequest request) const;

private:
  Folder folder_;
};

// clang-format on

} // namespace docs
