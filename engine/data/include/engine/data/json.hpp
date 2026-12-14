#pragma once

// JSON files: reading level and settings files, writing save files. See carcosa ADR-0014.
//
// Reading. Every access is checked and returns a Result, so a typo in a file
// becomes an error message instead of a crash:
//
//     Result<JsonDocument> doc = load_json_file(platform::asset_path("levels/demo.json"));
//     if (!doc) { log_error("{}", doc.error().message); return; }
//     JsonValue root = json_root(doc.value());
//
//     Result<f64> speed = json_get_number(root, "packet_speed");
//     Result<JsonValue> nodes = json_field(root, "nodes");
//     // ... check each Result, then for each node:
//     Result<JsonValue> node = json_element(nodes.value(), i);
//     Result<f64> x = json_get_number(node.value(), "x");
//
// Error messages name the file and where the value is:
//     levels/demo.json: line 7, column 12: unexpected character
//     levels/demo.json: nodes[2].x: expected a number, found a string
//
// Files may contain // and /* */ comments and trailing commas (a comma after the
// last element of a list); both are common in hand-edited files. A UTF-8 byte
// order mark at the start (added by some Windows editors) is skipped.
//
// Writing builds a document in memory, then turns it into indented text:
//
//     JsonBuilder builder = create_json_builder();
//     JsonObjectBuilder root = json_builder_root(builder);
//     json_set_number(root, "zoom", 1.5);
//     JsonArrayBuilder levels = json_add_array(root, "levels_done");
//     json_push_integer(levels, 3);
//     Result<std::string> text = write_json(builder);
//     if (text) { Result<void> saved = core::write_text_file(path, text.value()); }
//
// The library underneath is yyjson. Its handles (yyjson_val*, yyjson_mut_val*)
// are reachable here for anything this layer lacks: #include <yyjson.h>.

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "engine/core/result.hpp"
#include "engine/core/types.hpp"

// yyjson's types, declared here so this header does not include yyjson.h. The
// names are yyjson's, so our naming rules do not apply to them.
struct yyjson_doc;     // NOLINT(readability-identifier-naming)
struct yyjson_val;     // NOLINT(readability-identifier-naming)
struct yyjson_mut_doc; // NOLINT(readability-identifier-naming)
struct yyjson_mut_val; // NOLINT(readability-identifier-naming)

namespace engine::data {

namespace detail {

// The parsed document and the name of the file it came from (for errors).
struct JsonDocumentState;

// Frees the yyjson document. Defined in json.cpp.
struct JsonDocumentStateDeleter {
    void operator()(JsonDocumentState* state) const;
};

struct JsonBuilderDeleter {
    void operator()(yyjson_mut_doc* doc) const;
};

} // namespace detail

// --- Reading ------------------------------------------------------------------

// Owns a parsed JSON document. Move-only. Every JsonValue taken from it is valid
// only while the document exists.
struct JsonDocument {
    std::unique_ptr<detail::JsonDocumentState, detail::JsonDocumentStateDeleter> state;
};

// One value inside a JsonDocument: an object, array, number, string, bool or
// null. Cheap to pass around, but not free: it carries its path as a string.
struct JsonValue {
    const detail::JsonDocumentState* document = nullptr; // not owned
    yyjson_val* handle = nullptr;                        // not owned
    std::string path; // where the value is, for error messages: "nodes[2].x"; "" for the root
};

// Parses JSON text. source_name appears in error messages (usually the file
// name). The text is copied by yyjson; it may be freed after this call.
[[nodiscard]] core::Result<JsonDocument> parse_json(std::string_view text,
                                                    std::string_view source_name);

// read_file + parse_json; source_name is the path.
[[nodiscard]] core::Result<JsonDocument> load_json_file(std::string_view utf8_path);

// The top-level value of the document.
[[nodiscard]] JsonValue json_root(const JsonDocument& document);

// A field of an object. Fails if value is not an object or has no such field.
[[nodiscard]] core::Result<JsonValue> json_field(const JsonValue& object, std::string_view key);

// True if value is an object with this field (for optional fields).
[[nodiscard]] bool json_has_field(const JsonValue& object, std::string_view key);

// The keys of an object, in the order the file lists them; a key written twice
// appears twice. For files that refuse unknown or repeated fields. Fails if
// value is not an object.
[[nodiscard]] core::Result<std::vector<std::string>> json_object_keys(const JsonValue& object);

// The number of elements of an array. Fails if value is not an array.
[[nodiscard]] core::Result<std::size_t> json_array_size(const JsonValue& array);

// An element of an array. Fails if value is not an array or index is too big.
[[nodiscard]] core::Result<JsonValue> json_element(const JsonValue& array, std::size_t index);

// The value itself, checked. A number may be written with or without a
// fraction (3 or 3.5); an integer must be written without one, and must fit.
[[nodiscard]] core::Result<f64> json_as_number(const JsonValue& value);
[[nodiscard]] core::Result<i64> json_as_integer(const JsonValue& value);
[[nodiscard]] core::Result<bool> json_as_bool(const JsonValue& value);
[[nodiscard]] core::Result<std::string> json_as_string(const JsonValue& value);

// json_field followed by json_as_*: the most common case, a field of a type.
[[nodiscard]] core::Result<f64> json_get_number(const JsonValue& object, std::string_view key);
[[nodiscard]] core::Result<i64> json_get_integer(const JsonValue& object, std::string_view key);
[[nodiscard]] core::Result<bool> json_get_bool(const JsonValue& object, std::string_view key);
[[nodiscard]] core::Result<std::string> json_get_string(const JsonValue& object,
                                                        std::string_view key);

// An error about value, in the same format as the errors above, for checks the
// application makes itself: json_error(node, "must be between 0 and 1").
[[nodiscard]] core::Error json_error(const JsonValue& value, std::string_view message);

// --- Writing ------------------------------------------------------------------

// Owns a document being built. Move-only.
struct JsonBuilder {
    std::unique_ptr<yyjson_mut_doc, detail::JsonBuilderDeleter> doc;
};

// An object or array inside a JsonBuilder; valid while the builder exists.
struct JsonObjectBuilder {
    yyjson_mut_doc* doc;    // not owned
    yyjson_mut_val* handle; // not owned
};
struct JsonArrayBuilder {
    yyjson_mut_doc* doc;    // not owned
    yyjson_mut_val* handle; // not owned
};

[[nodiscard]] JsonBuilder create_json_builder();

// Makes the top-level value an empty object and returns it.
[[nodiscard]] JsonObjectBuilder json_builder_root(JsonBuilder& builder);

// Adds a field to an object. Keys and strings are copied. Set each key only
// once per object: a repeated key is written twice, which JSON readers handle
// differently.
void json_set_number(JsonObjectBuilder object, std::string_view key, f64 value);
// A float, written with the fewest digits that read back as the same float:
// 0.1f is written 0.1, where json_set_number would write 0.10000000149011612.
void json_set_float(JsonObjectBuilder object, std::string_view key, f32 value);
void json_set_integer(JsonObjectBuilder object, std::string_view key, i64 value);
void json_set_bool(JsonObjectBuilder object, std::string_view key, bool value);
void json_set_string(JsonObjectBuilder object, std::string_view key, std::string_view value);
[[nodiscard]] JsonObjectBuilder json_add_object(JsonObjectBuilder object, std::string_view key);
[[nodiscard]] JsonArrayBuilder json_add_array(JsonObjectBuilder object, std::string_view key);

// Appends an element to an array.
void json_push_number(JsonArrayBuilder array, f64 value);
void json_push_integer(JsonArrayBuilder array, i64 value);
void json_push_bool(JsonArrayBuilder array, bool value);
void json_push_string(JsonArrayBuilder array, std::string_view value);
[[nodiscard]] JsonObjectBuilder json_push_object(JsonArrayBuilder array);
[[nodiscard]] JsonArrayBuilder json_push_array(JsonArrayBuilder array);

// The document as strict JSON text, indented with two spaces, ending with a
// newline. Numbers that are not finite (infinity, NaN) cannot be written in JSON
// and make this fail.
[[nodiscard]] core::Result<std::string> write_json(const JsonBuilder& builder);

} // namespace engine::data
