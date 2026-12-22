#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <schemacpp/schemacpp.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// The tools of the example: a notebook that lasts as long as the server runs.
namespace notes {

using namespace schemacpp::annotations;

enum class Kind : std::uint8_t {
  idea,
  task,
  reference,
};

inline void trim(std::string& text) {
  constexpr std::string_view blanks{" \t\r\n"};
  text.erase(text.find_last_not_of(blanks) + 1);
  text.erase(0, text.find_first_not_of(blanks));
}

// clang-format does not know annotations, and tears them from what they annotate.
// clang-format off

struct NewNote {
  [[= description{"A few words to know the note by"},
    = normalize<&trim>, = length{.min = 1, .max = 80}]]
  std::string title;

  std::string text;

  Kind kind{Kind::idea};

  [[= description{"Words to group notes by"}, = items{.max = 8}]]
  std::vector<std::string> labels{};
};

// Members with initializers rather than parameters with default arguments, so that a
// model can give any of them without the others.
struct FindRequest {
  [[= description{"Text in the title or the body of a note. Null for any"}]]
  std::optional<std::string> text{};

  [[= description{"Null for any"}]]
  std::optional<Kind> kind{};

  [[= description{"How many notes to return"}, = range{.min = 1, .max = 50}]]
  std::size_t limit{10};
};

struct Summary {
  std::int64_t id;
  std::string title;
  Kind kind;
};

struct Found {
  [[= description{"The newest is first"}]]
  std::vector<Summary> notes;
  [[= description{"How many notes match, returned or not"}]]
  std::size_t total;
};

struct Label {
  std::string label;
  std::size_t notes;
};

class Notebook {
public:
  [[= schemacpp::tool{"Write a note"}]]
  Summary add_note(NewNote note) {
    const auto id = ++last_id_;
    return summary_of(*notes_.emplace(id, std::move(note)).first);
  }

  [[= schemacpp::tool{"Find notes by their text or kind"}]]
  Found find_notes(FindRequest request) const {
    Found found{};
    for (const auto& entry : notes_) {
      const NewNote& note = entry.second;
      if ((request.text && !note.title.contains(*request.text) &&
           !note.text.contains(*request.text)) ||
          (request.kind && note.kind != *request.kind)) {
        continue;
      }
      if (++found.total <= request.limit) {
        found.notes.push_back(summary_of(entry));
      }
    }
    return found;
  }

  [[= schemacpp::tool{"List the labels in use"}]]
  std::vector<Label> list_labels() const {
    std::map<std::string, std::size_t> counts{};
    for (const auto& [id, note] : notes_) {
      for (const auto& label : note.labels) {
        ++counts[label];
      }
    }
    std::vector<Label> labels{};
    for (const auto& [label, count] : counts) {
      labels.push_back({.label = label, .notes = count});
    }
    return labels;
  }

  [[= schemacpp::tool{"Read the text of a note"}]]
  schemacpp::Result<std::string>
  read_note([[= description{"As add_note and find_notes give it"}]] std::int64_t id) const {
    const auto note = notes_.find(id);
    if (note == notes_.end()) {
      return missing(id);
    }
    return note->second.text;
  }

  [[= schemacpp::tool{"Delete a note"}]]
  schemacpp::Status delete_note(std::int64_t id) {
    if (notes_.erase(id) == 0) {
      return missing(id);
    }
    return {};
  }

private:
  using Notes = std::map<std::int64_t, NewNote, std::greater<>>;

  static Summary summary_of(const Notes::value_type& entry) {
    return {.id = entry.first, .title = entry.second.title, .kind = entry.second.kind};
  }

  // A refusal goes to the model, so it says what to do next.
  static std::unexpected<schemacpp::Error> missing(const std::int64_t id) {
    return schemacpp::fail("there is no note " + std::to_string(id) +
                           "; find_notes lists those there are");
  }

  Notes notes_{};
  std::int64_t last_id_{};
};

// clang-format on

} // namespace notes
