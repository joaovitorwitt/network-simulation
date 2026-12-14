#include <engine/core/file.hpp>
#include <engine/core/result.hpp>
#include <engine/core/types.hpp>
#include <engine/data/json.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using engine::f64;
using engine::i64;
using engine::core::Result;
using engine::data::JsonDocument;
using engine::data::JsonValue;

namespace {

// Parses text that the test knows is valid.
JsonDocument parse(std::string_view text) {
    Result<JsonDocument> doc = engine::data::parse_json(text, "test.json");
    REQUIRE(doc.has_value());
    return std::move(doc.value());
}

// The error message of a Result that the test expects to have failed.
template <typename T>
std::string error_of(const Result<T>& result) {
    // == false instead of REQUIRE_FALSE: clang-tidy misreads REQUIRE_FALSE inside
    // Catch2 (a false positive in its analyzer).
    REQUIRE(result.has_value() == false);
    return result.error().message;
}

constexpr std::string_view Level = R"({
    // A comment: allowed in our JSON files.
    "name": "Demo",
    "packet_speed": 0.75,
    "lives": 3,
    "tutorial": true,
    "nodes": [
        {"x": 10, "y": 20.5},
        {"x": -4, "y": "oops"},
    ],
})";

} // namespace

TEST_CASE("fields of each type are read", "[data][json]") {
    const JsonDocument doc = parse(Level);
    const JsonValue root = engine::data::json_root(doc);

    CHECK(engine::data::json_get_string(root, "name").value() == "Demo");
    CHECK(engine::data::json_get_number(root, "packet_speed").value() == 0.75);
    CHECK(engine::data::json_get_integer(root, "lives").value() == 3);
    CHECK(engine::data::json_get_bool(root, "tutorial").value() == true);
    // An integer is also a number.
    CHECK(engine::data::json_get_number(root, "lives").value() == 3.0);
}

TEST_CASE("array elements are read by index", "[data][json]") {
    const JsonDocument doc = parse(Level);
    const JsonValue nodes = engine::data::json_field(engine::data::json_root(doc), "nodes").value();

    REQUIRE(engine::data::json_array_size(nodes).value() == 2);
    const JsonValue first = engine::data::json_element(nodes, 0).value();
    CHECK(engine::data::json_get_number(first, "x").value() == 10.0);
    CHECK(engine::data::json_get_number(first, "y").value() == 20.5);
    const JsonValue second = engine::data::json_element(nodes, 1).value();
    CHECK(engine::data::json_get_integer(second, "x").value() == -4);
}

TEST_CASE("errors name the file and the path of the value", "[data][json]") {
    const JsonDocument doc = parse(Level);
    const JsonValue root = engine::data::json_root(doc);
    const JsonValue nodes = engine::data::json_field(root, "nodes").value();
    const JsonValue second = engine::data::json_element(nodes, 1).value();

    CHECK(error_of(engine::data::json_get_number(second, "y")) ==
          "test.json: nodes[1].y: expected a number, found a string");
    CHECK(error_of(engine::data::json_get_number(root, "speed")) ==
          "test.json: missing field \"speed\"");
    CHECK(error_of(engine::data::json_element(nodes, 2)) ==
          "test.json: nodes: index 2 is out of range (the array has 2 elements)");
    CHECK(error_of(engine::data::json_get_integer(root, "packet_speed")) ==
          "test.json: packet_speed: expected an integer, found a number with a fraction");
    CHECK(error_of(engine::data::json_field(nodes, "x")) ==
          "test.json: nodes: expected an object, found an array");
    CHECK(engine::data::json_error(second, "is not reachable").message ==
          "test.json: nodes[1]: is not reachable");
}

TEST_CASE("json_has_field finds optional fields", "[data][json]") {
    const JsonDocument doc = parse(Level);
    const JsonValue root = engine::data::json_root(doc);

    CHECK(engine::data::json_has_field(root, "name"));
    CHECK(engine::data::json_has_field(root, "music") == false);
    // Not an object: no fields at all.
    const JsonValue name = engine::data::json_field(root, "name").value();
    CHECK(engine::data::json_has_field(name, "x") == false);
}

TEST_CASE("a UTF-8 byte order mark at the start is skipped", "[data][json]") {
    // EF BB BF: the byte order mark, then a normal document.
    const JsonDocument doc = parse("\xEF\xBB\xBF{\"a\": 1}");

    CHECK(engine::data::json_get_integer(engine::data::json_root(doc), "a").value() == 1);
}

TEST_CASE("syntax errors report line and column", "[data][json]") {
    const Result<JsonDocument> doc =
        engine::data::parse_json("{\n  \"a\": 1,\n  \"b\": ?\n}", "bad.json");

    const std::string message = error_of(doc);
    CHECK(message.starts_with("bad.json: line 3, column 8: "));
}

TEST_CASE("integers that do not fit in i64 are rejected", "[data][json]") {
    const JsonDocument doc = parse(R"({"big": 18446744073709551615, "min": -9223372036854775808})");
    const JsonValue root = engine::data::json_root(doc);

    CHECK(error_of(engine::data::json_get_integer(root, "big")) ==
          "test.json: big: integer is too large");
    CHECK(engine::data::json_get_integer(root, "min").value() == std::numeric_limits<i64>::min());
}

TEST_CASE("strings keep UTF-8 text and escapes", "[data][json]") {
    const JsonDocument doc = parse(R"({"text": "Configuração\né"})");

    CHECK(engine::data::json_get_string(engine::data::json_root(doc), "text").value() ==
          "Configuração\né");
}

TEST_CASE("a built document is written as indented JSON", "[data][json]") {
    engine::data::JsonBuilder builder = engine::data::create_json_builder();
    const engine::data::JsonObjectBuilder root = engine::data::json_builder_root(builder);
    engine::data::json_set_string(root, "name", "save");
    engine::data::json_set_integer(root, "version", 1);
    engine::data::json_set_bool(root, "muted", false);
    const engine::data::JsonObjectBuilder camera = engine::data::json_add_object(root, "camera");
    engine::data::json_set_number(camera, "zoom", 1.5);
    const engine::data::JsonArrayBuilder done = engine::data::json_add_array(root, "done");
    engine::data::json_push_integer(done, 3);
    engine::data::json_push_string(done, "bonus");

    const Result<std::string> text = engine::data::write_json(builder);

    REQUIRE(text.has_value());
    CHECK(text.value() == R"({
  "name": "save",
  "version": 1,
  "muted": false,
  "camera": {
    "zoom": 1.5
  },
  "done": [
    3,
    "bonus"
  ]
}
)");
}

TEST_CASE("written JSON reads back to the same values", "[data][json]") {
    engine::data::JsonBuilder builder = engine::data::create_json_builder();
    const engine::data::JsonObjectBuilder root = engine::data::json_builder_root(builder);
    // A key that is not a literal: the builder must copy it.
    std::string key = "temporary_key";
    engine::data::json_set_number(root, key, 0.1);
    key = "overwritten";
    const engine::data::JsonArrayBuilder points = engine::data::json_add_array(root, "points");
    const engine::data::JsonObjectBuilder point = engine::data::json_push_object(points);
    engine::data::json_set_number(point, "x", -2.25);

    const JsonDocument doc = parse(engine::data::write_json(builder).value());
    const JsonValue read_root = engine::data::json_root(doc);

    CHECK(engine::data::json_get_number(read_root, "temporary_key").value() == 0.1);
    const JsonValue read_points = engine::data::json_field(read_root, "points").value();
    const JsonValue read_point = engine::data::json_element(read_points, 0).value();
    CHECK(engine::data::json_get_number(read_point, "x").value() == -2.25);
}

TEST_CASE("json_object_keys lists keys in file order, repeats included", "[data][json]") {
    const JsonDocument doc = parse(R"({"b": 1, "a": {"x": 2}, "b": 3, "list": []})");
    const JsonValue root = engine::data::json_root(doc);

    const Result<std::vector<std::string>> keys = engine::data::json_object_keys(root);

    REQUIRE(keys.has_value());
    CHECK(keys.value() == std::vector<std::string>{"b", "a", "b", "list"});
    const Result<JsonValue> list = engine::data::json_field(root, "list");
    REQUIRE(list.has_value());
    CHECK(error_of(engine::data::json_object_keys(list.value())) ==
          "test.json: list: expected an object, found an array");
}

TEST_CASE("json_set_float writes the shortest text of a float", "[data][json]") {
    engine::data::JsonBuilder builder = engine::data::create_json_builder();
    const engine::data::JsonObjectBuilder root = engine::data::json_builder_root(builder);
    engine::data::json_set_float(root, "x", 0.1f);

    const Result<std::string> text = engine::data::write_json(builder);

    REQUIRE(text.has_value());
    CHECK(text.value() == "{\n  \"x\": 0.1\n}\n");
    const JsonDocument doc = parse(text.value());
    const Result<f64> x = engine::data::json_get_number(engine::data::json_root(doc), "x");
    REQUIRE(x.has_value());
    CHECK(static_cast<float>(x.value()) == 0.1f);
}

TEST_CASE("numbers that are not finite cannot be written", "[data][json]") {
    engine::data::JsonBuilder builder = engine::data::create_json_builder();
    const engine::data::JsonObjectBuilder root = engine::data::json_builder_root(builder);
    engine::data::json_set_number(root, "bad", std::numeric_limits<f64>::infinity());

    const Result<std::string> text = engine::data::write_json(builder);

    CHECK(error_of(text).starts_with("could not write JSON: "));
}

TEST_CASE("load_json_file reads a file and names it in errors", "[data][json]") {
    const std::u8string utf8 =
        (std::filesystem::temp_directory_path() / u8"engine_json_test.json").u8string();
    const std::string path{utf8.begin(), utf8.end()};
    REQUIRE(engine::core::write_text_file(path, R"({"x": "1"})").has_value());

    const Result<JsonDocument> doc = engine::data::load_json_file(path);

    REQUIRE(doc.has_value());
    CHECK(error_of(engine::data::json_get_number(engine::data::json_root(doc.value()), "x")) ==
          path + ": x: expected a number, found a string");
    std::filesystem::remove(std::filesystem::path{utf8});
}

TEST_CASE("load_json_file reports a missing file", "[data][json]") {
    const Result<JsonDocument> doc = engine::data::load_json_file("does/not/exist.json");

    CHECK(error_of(doc).starts_with("could not open"));
}
