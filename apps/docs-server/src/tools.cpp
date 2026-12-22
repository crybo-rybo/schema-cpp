#include "tools.hpp"

#include <algorithm>
#include <functional>
#include <iterator>
#include <sstream>
#include <string_view>
#include <tuple>

namespace docs {
namespace {

// What a model gets at once, in bytes. Claude Code takes a result of more than 50,000
// characters out of the conversation.
constexpr std::size_t longest_part = 40'000;
// A longer line is data, such as an image in base64.
constexpr std::size_t longest_line = 2000;
constexpr std::size_t longest_excerpt = 200;

// ASCII letters alone. Others match only as they are written.
std::string lowered(std::string text) {
  for (char& byte : text) {
    if (byte >= 'A' && byte <= 'Z') {
      byte = static_cast<char>(byte - 'A' + 'a');
    }
  }
  return text;
}

// Cuts a long line between two characters, not inside one.
std::string clipped(std::string line, std::size_t length) {
  if (line.size() > length) {
    while (length > 0 && (static_cast<unsigned char>(line[length]) & 0xC0U) == 0x80U) {
      --length;
    }
    line.resize(length);
    line += " [line cut here]";
  }
  return line;
}

std::vector<std::string> terms_of(const SearchRequest& request) {
  auto query = lowered(request.query);
  if (request.match == Match::phrase) {
    return {std::move(query)};
  }
  std::istringstream words{std::move(query)};
  return {std::istream_iterator<std::string>{words}, {}};
}

// The lines of a section above its first subsection.
struct Passage {
  std::string section{};
  std::string heading{};
  std::size_t first{};
  std::size_t last{};
};

std::vector<Passage> passages_of(const Document& document) {
  std::vector<Passage> passages{{.first = 1}}; // What stands above the first heading.
  for (const auto& section : document.sections) {
    passages.back().last = section.line - 1;
    passages.push_back({.section = section.section,
                        .heading = section.heading,
                        .first = section.line});
  }
  passages.back().last = document.lines.size();
  return passages;
}

struct Candidate {
  Hit hit;
  // Terms in the heading, terms in the best line, lines with a term: more is better.
  std::tuple<std::size_t, std::size_t, std::size_t> rank{};
};

std::optional<Candidate> match_of(const Document& document, const Passage& passage,
                                  const std::vector<std::string>& terms) {
  std::vector<bool> seen(terms.size());
  std::size_t best{};
  std::size_t best_line{};
  std::size_t matching_lines{};
  for (std::size_t line = passage.first; line <= passage.last; ++line) {
    const auto text = lowered(document.lines[line - 1]);
    std::size_t count{};
    for (std::size_t index = 0; index < terms.size(); ++index) {
      if (text.contains(terms[index])) {
        seen[index] = true;
        ++count;
      }
    }
    matching_lines += count > 0 ? 1 : 0;
    if (count > best) {
      best = count;
      best_line = line;
    }
  }
  if (best == 0 || !std::ranges::all_of(seen, std::identity{})) {
    return std::nullopt;
  }
  const auto heading = lowered(passage.heading);
  const auto in_heading = std::ranges::count_if(
      terms, [&](const std::string& term) { return heading.contains(term); });
  return Candidate{
      .hit = {.document = document.path,
              .section = passage.section,
              .heading = passage.heading,
              .line = best_line,
              .text = clipped(document.lines[best_line - 1], longest_excerpt),
              .matching_lines = matching_lines},
      .rank = {static_cast<std::size_t>(in_heading), best, matching_lines},
  };
}

} // namespace

schemacpp::Result<std::vector<ListedDocument>>
Tools::list_documents(const ListRequest request) const {
  std::string prefix = request.folder.value_or("");
  if (!prefix.empty() && !prefix.ends_with('/')) {
    prefix += '/';
  }
  std::vector<ListedDocument> listed{};
  for (const auto& document : folder_.documents()) {
    if (document.path.starts_with(prefix)) {
      listed.push_back({.path = document.path,
                        .title = document.title(),
                        .lines = document.lines.size()});
    }
  }
  if (listed.empty() && !prefix.empty()) {
    return schemacpp::fail("there is no document below \"" + *request.folder +
                           "\"; leave out folder to list all documents");
  }
  return listed;
}

schemacpp::Result<std::vector<Section>>
Tools::outline_document(const OutlineRequest request) const {
  return folder_.read(request.document).transform([&](Document document) {
    std::erase_if(document.sections, [&](const Section& section) {
      return section.level > request.max_level;
    });
    return std::move(document.sections);
  });
}

schemacpp::Result<SearchResult>
Tools::search_documents(const SearchRequest request) const {
  std::vector<Document> documents{};
  if (request.document) {
    auto document = folder_.read(*request.document);
    if (!document) {
      return std::unexpected{document.error()};
    }
    documents.push_back(*std::move(document));
  } else {
    documents = folder_.documents();
  }

  const auto terms = terms_of(request);
  std::vector<Candidate> matches{};
  for (const auto& document : documents) {
    for (const auto& passage : passages_of(document)) {
      if (auto match = match_of(document, passage, terms)) {
        matches.push_back(*std::move(match));
      }
    }
  }
  std::ranges::stable_sort(matches, std::greater{}, &Candidate::rank);

  SearchResult result{.hits = {}, .total = matches.size()};
  matches.resize(std::min(matches.size(), request.limit));
  for (auto& match : matches) {
    result.hits.push_back(std::move(match.hit));
  }
  return result;
}

schemacpp::Result<std::string> Tools::read_document(const ReadRequest request) const {
  const auto document = folder_.read(request.document);
  if (!document) {
    return std::unexpected{document.error()};
  }
  std::size_t first = 1;
  std::size_t last = document->lines.size();
  // A hit above the first heading has an empty section.
  if (request.section && !request.section->empty()) {
    const auto section = document->find(*request.section);
    if (!section) {
      return std::unexpected{section.error()};
    }
    first = section->line;
    last = section->line + section->lines - 1;
  }
  if (last == 0) { // An empty document has no line to start from.
    return std::string{};
  }
  if (request.from_line) {
    if (*request.from_line < first || *request.from_line > last) {
      return schemacpp::fail("from_line must be from " + std::to_string(first) +
                             " to " + std::to_string(last) + " here");
    }
    first = *request.from_line;
  }

  std::string text{};
  std::size_t next = first;
  while (next <= last && next - first < request.max_lines &&
         text.size() < longest_part) {
    text += clipped(document->lines[next - 1], longest_line) + '\n';
    ++next;
  }
  if (next <= last) {
    text += "\n[This is lines " + std::to_string(first) + " to " +
            std::to_string(next - 1) + ". There is more, up to line " +
            std::to_string(last) + ": go on with from_line " + std::to_string(next) +
            ".]\n";
  }
  return text;
}

} // namespace docs
