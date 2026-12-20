#include <optional>
#include <print>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <string_view>
#include <utility>

struct Capacity {
  [[ = scrydantic::name{"maxSeats"}, = scrydantic::range{.min = 1} ]] int seats;
};

struct Booking {
  std::string room;
  std::optional<std::string> note;
  [[= scrydantic::flatten]] Capacity capacity;
  int guests;

  [[= scrydantic::validator]] scrydantic::Status enough_seats() const {
    if (guests > capacity.seats) {
      return scrydantic::fail("needs a seat for every guest");
    }
    return {};
  }
};

using Update = scrydantic::patch_t<Booking>;

bool show(const Update& update, std::string_view expected) {
  const auto json = scrydantic::encode(update);
  if (!json) {
    std::println("{}", json.error().message);
    return false;
  }
  std::println("Update {}", json->text);
  scrydantic::for_each_change(update, [](std::string_view key, const auto&) {
    std::println("  Changing {}", key);
  });
  return json->text == expected;
}

bool matches(const Booking& booking, std::string_view room, int seats, int guests) {
  return booking.room == room && !booking.note && booking.capacity.seats == seats &&
         booking.guests == guests;
}

int main() {
  Booking booking{"A", "Projector", {8}, 6};
  constexpr std::string_view input = R"({"maxSeats":12,"note":null})";
  auto incoming = scrydantic::decode<Update>(input);
  if (!incoming) {
    std::println("{}", incoming.error().message);
    return 1;
  }

  // Consume this patch once. The omitted room and guest count stay unchanged.
  if (!show(*incoming, input) ||
      !scrydantic::apply_patch(booking, std::move(*incoming)) ||
      !matches(booking, "A", 12, 6)) {
    return 1;
  }

  // Apply a reusable edit to two bookings.
  Booking other{"B", "Whiteboard", {9}, 4};
  Update edit{};
  scrydantic::set_field(edit.room, "C");
  scrydantic::clear_field(edit.note);
  scrydantic::omit_field(edit.capacity.seats);
  if (!show(edit, R"({"note":null,"room":"C"})") ||
      !scrydantic::apply_patch(booking, edit) ||
      !scrydantic::apply_patch(other, edit) || !matches(booking, "C", 12, 6) ||
      !matches(other, "C", 9, 4)) {
    return 1;
  }

  // Four seats pass the field constraint, but six guests need more.
  Booking proposed = booking;
  proposed.capacity.seats = 4;
  proposed.room = "D";
  const auto rejected =
      scrydantic::apply_patch(booking, scrydantic::diff(booking, proposed));
  if (rejected || !matches(booking, "C", 12, 6)) {
    return 1;
  }
  std::println("Rejected {}", rejected.error().message);
  return 0;
}
