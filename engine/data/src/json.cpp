#include "engine/data/json.hpp"

#include <yyjson.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "engine/core/assert.hpp"
#include "engine/core/file.hpp"
#include "engine/core/result.hpp"
#include "engine/core/types.hpp"

namespace engine::data {

namespace detail {

struct JsonDocumentState {
    yyjson_doc* doc = nullptr; // owned: freed by the deleter
    std::string source_name;
};

void JsonDocumentStateDeleter::operator()(JsonDocumentState* state) const {
    yyjson_doc_free(state->doc);
    std::default_delete<JsonDocumentState>{}(state);
}

void JsonBuilderDeleter::operator()(yyjson_mut_doc* doc) const {
    yyjson_mut_doc_free(doc);
}

} // namespace detail

namespace {

// Extensions to strict JSON accepted when reading (carcosa ADR-0014): // and /* */
// comments, a comma after the last element of an array or object, and a UTF-8
// byte order mark (3 bytes some Windows editors put at the start of a file).
constexpr yyjson_read_flag ReadFlags =
    YYJSON_READ_ALLOW_COMMENTS | YYJSON_READ_ALLOW_TRAILING_COMMAS | YYJSON_READ_ALLOW_BOM;

// Indented with two spaces, with a final newline, like a hand-written file.
constexpr yyjson_write_flag WriteFlags =
    YYJSON_WRITE_PRETTY_TWO_SPACES | YYJSON_WRITE_NEWLINE_AT_END;

// "a string", "an array", ... for error messages.
std::string_view describe(const yyjson_val* value) {
    if (yyjson_is_obj(value)) {
        return "an object";
    }
    if (yyjson_is_arr(value)) {
        return "an array";
    }
    if (yyjson_is_str(value)) {
        return "a string";
    }
    if (yyjson_is_bool(value)) {
        return "a boolean";
    }
    if (yyjson_is_null(value)) {
        return "null";
    }
    if (yyjson_is_int(value)) {
        return "an integer";
    }
    if (yyjson_is_real(value)) {
        return "a number with a fraction";
    }
    return "an unknown value";
}

// "levels/demo.json: nodes[2].x: <message>"; the root has no path.
core::Error make_error(const detail::JsonDocumentState* document, std::string_view path,
                       std::string_view message) {
    if (path.empty()) {
        return core::Error{std::format("{}: {}", document->source_name, message)};
    }
    return core::Error{std::format("{}: {}: {}", document->source_name, path, message)};
}

core::Error type_error(const JsonValue& value, std::string_view expected) {
    return make_error(value.document, value.path,
                      std::format("expected {}, found {}", expected, describe(value.handle)));
}

void check_value(const JsonValue& value) {
    NETSIM_ASSERT(value.document != nullptr && value.handle != nullptr,
                  "JsonValue must come from a JsonDocument");
}

// Copies a key or string into the builder's memory; yyjson's functions that
// take a const char* would only keep the pointer.
yyjson_mut_val* copy_string(yyjson_mut_doc* doc, std::string_view text) {
    return yyjson_mut_strncpy(doc, text.data(), text.size());
}

void add_field(JsonObjectBuilder object, std::string_view key, yyjson_mut_val* value) {
    NETSIM_ASSERT(object.doc != nullptr && object.handle != nullptr,
                  "JsonObjectBuilder must come from a JsonBuilder");
    yyjson_mut_obj_add(object.handle, copy_string(object.doc, key), value);
}

void add_element(JsonArrayBuilder array, yyjson_mut_val* value) {
    NETSIM_ASSERT(array.doc != nullptr && array.handle != nullptr,
                  "JsonArrayBuilder must come from a JsonBuilder");
    yyjson_mut_arr_append(array.handle, value);
}

} // namespace

// --- Reading ------------------------------------------------------------------

core::Result<JsonDocument> parse_json(std::string_view text, std::string_view source_name) {
    yyjson_read_err error{};
    // yyjson_read_opts takes a char* because one of its modes (YYJSON_READ_INSITU,
    // not used here) parses in place. Without that flag the text is only read,
    // so removing const is safe.
    yyjson_doc* doc =
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
        yyjson_read_opts(const_cast<char*>(text.data()), text.size(), ReadFlags, nullptr, &error);
    if (doc == nullptr) {
        // yyjson reports a byte position; editors show lines and columns.
        std::size_t line = 0;
        std::size_t column = 0;
        std::size_t character = 0;
        if (yyjson_locate_pos(text.data(), text.size(), error.pos, &line, &column, &character)) {
            return core::Error{
                std::format("{}: line {}, column {}: {}", source_name, line, column, error.msg),
            };
        }
        return core::Error{std::format("{}: {}", source_name, error.msg)};
    }

    auto state = std::make_unique<detail::JsonDocumentState>();
    state->doc = doc;
    state->source_name = source_name;
    return JsonDocument{
        .state =
            std::unique_ptr<detail::JsonDocumentState, detail::JsonDocumentStateDeleter>{
                state.release()},
    };
}

core::Result<JsonDocument> load_json_file(std::string_view utf8_path) {
    core::Result<std::vector<u8>> bytes = core::read_file(utf8_path);
    if (!bytes) {
        return bytes.error();
    }
    // The same bytes, seen as char instead of u8 (same size and layout).
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const std::string_view text{reinterpret_cast<const char*>(bytes.value().data()),
                                bytes.value().size()};
    return parse_json(text, utf8_path);
}

JsonValue json_root(const JsonDocument& document) {
    NETSIM_ASSERT(document.state != nullptr, "json_root needs a live JsonDocument");
    return JsonValue{
        .document = document.state.get(),
        .handle = yyjson_doc_get_root(document.state->doc),
        .path = {},
    };
}

core::Result<JsonValue> json_field(const JsonValue& object, std::string_view key) {
    check_value(object);
    if (!yyjson_is_obj(object.handle)) {
        return type_error(object, "an object");
    }
    yyjson_val* field = yyjson_obj_getn(object.handle, key.data(), key.size());
    if (field == nullptr) {
        return make_error(object.document, object.path, std::format("missing field \"{}\"", key));
    }
    return JsonValue{
        .document = object.document,
        .handle = field,
        .path = object.path.empty() ? std::string{key} : std::format("{}.{}", object.path, key),
    };
}

bool json_has_field(const JsonValue& object, std::string_view key) {
    check_value(object);
    return yyjson_is_obj(object.handle) &&
           yyjson_obj_getn(object.handle, key.data(), key.size()) != nullptr;
}

core::Result<std::vector<std::string>> json_object_keys(const JsonValue& object) {
    check_value(object);
    if (!yyjson_is_obj(object.handle)) {
        return type_error(object, "an object");
    }
    std::vector<std::string> keys;
    keys.reserve(yyjson_obj_size(object.handle));
    yyjson_obj_iter iter = yyjson_obj_iter_with(object.handle);
    for (const yyjson_val* key = yyjson_obj_iter_next(&iter); key != nullptr;
         key = yyjson_obj_iter_next(&iter)) {
        keys.emplace_back(yyjson_get_str(key), yyjson_get_len(key));
    }
    return keys;
}

core::Result<std::size_t> json_array_size(const JsonValue& array) {
    check_value(array);
    if (!yyjson_is_arr(array.handle)) {
        return type_error(array, "an array");
    }
    return yyjson_arr_size(array.handle);
}

core::Result<JsonValue> json_element(const JsonValue& array, std::size_t index) {
    check_value(array);
    if (!yyjson_is_arr(array.handle)) {
        return type_error(array, "an array");
    }
    const std::size_t size = yyjson_arr_size(array.handle);
    if (index >= size) {
        return make_error(
            array.document, array.path,
            std::format("index {} is out of range (the array has {} elements)", index, size));
    }
    return JsonValue{
        .document = array.document,
        // Constant time when the array holds only numbers, strings, booleans or
        // nulls; with objects or arrays inside, yyjson walks from the start.
        // Fine for the small arrays of level and save files.
        .handle = yyjson_arr_get(array.handle, index),
        .path = std::format("{}[{}]", array.path, index),
    };
}

core::Result<f64> json_as_number(const JsonValue& value) {
    check_value(value);
    if (!yyjson_is_num(value.handle)) {
        return type_error(value, "a number");
    }
    return yyjson_get_num(value.handle);
}

core::Result<i64> json_as_integer(const JsonValue& value) {
    check_value(value);
    // yyjson stores integers as signed (negative ones) or unsigned (the rest).
    if (yyjson_is_sint(value.handle)) {
        return yyjson_get_sint(value.handle);
    }
    if (yyjson_is_uint(value.handle)) {
        const std::uint64_t number = yyjson_get_uint(value.handle);
        if (number > static_cast<std::uint64_t>(std::numeric_limits<i64>::max())) {
            return make_error(value.document, value.path, "integer is too large");
        }
        return static_cast<i64>(number);
    }
    return type_error(value, "an integer");
}

core::Result<bool> json_as_bool(const JsonValue& value) {
    check_value(value);
    if (!yyjson_is_bool(value.handle)) {
        return type_error(value, "a boolean");
    }
    return yyjson_get_bool(value.handle);
}

core::Result<std::string> json_as_string(const JsonValue& value) {
    check_value(value);
    if (!yyjson_is_str(value.handle)) {
        return type_error(value, "a string");
    }
    // The length is stored, so strings may contain zero bytes ("\u0000").
    return std::string{yyjson_get_str(value.handle), yyjson_get_len(value.handle)};
}

core::Result<f64> json_get_number(const JsonValue& object, std::string_view key) {
    core::Result<JsonValue> field = json_field(object, key);
    if (!field) {
        return field.error();
    }
    return json_as_number(field.value());
}

core::Result<i64> json_get_integer(const JsonValue& object, std::string_view key) {
    core::Result<JsonValue> field = json_field(object, key);
    if (!field) {
        return field.error();
    }
    return json_as_integer(field.value());
}

core::Result<bool> json_get_bool(const JsonValue& object, std::string_view key) {
    core::Result<JsonValue> field = json_field(object, key);
    if (!field) {
        return field.error();
    }
    return json_as_bool(field.value());
}

core::Result<std::string> json_get_string(const JsonValue& object, std::string_view key) {
    core::Result<JsonValue> field = json_field(object, key);
    if (!field) {
        return field.error();
    }
    return json_as_string(field.value());
}

core::Error json_error(const JsonValue& value, std::string_view message) {
    check_value(value);
    return make_error(value.document, value.path, message);
}

// --- Writing ------------------------------------------------------------------

JsonBuilder create_json_builder() {
    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    NETSIM_ASSERT(doc != nullptr, "out of memory creating a JSON document");
    return JsonBuilder{.doc = std::unique_ptr<yyjson_mut_doc, detail::JsonBuilderDeleter>{doc}};
}

JsonObjectBuilder json_builder_root(JsonBuilder& builder) {
    NETSIM_ASSERT(builder.doc != nullptr, "json_builder_root needs a live JsonBuilder");
    yyjson_mut_doc* doc = builder.doc.get();
    yyjson_mut_val* root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    return JsonObjectBuilder{.doc = doc, .handle = root};
}

void json_set_number(JsonObjectBuilder object, std::string_view key, f64 value) {
    add_field(object, key, yyjson_mut_real(object.doc, value));
}

void json_set_float(JsonObjectBuilder object, std::string_view key, f32 value) {
    add_field(object, key, yyjson_mut_float(object.doc, value));
}

void json_set_integer(JsonObjectBuilder object, std::string_view key, i64 value) {
    add_field(object, key, yyjson_mut_sint(object.doc, value));
}

void json_set_bool(JsonObjectBuilder object, std::string_view key, bool value) {
    add_field(object, key, yyjson_mut_bool(object.doc, value));
}

void json_set_string(JsonObjectBuilder object, std::string_view key, std::string_view value) {
    add_field(object, key, copy_string(object.doc, value));
}

JsonObjectBuilder json_add_object(JsonObjectBuilder object, std::string_view key) {
    yyjson_mut_val* child = yyjson_mut_obj(object.doc);
    add_field(object, key, child);
    return JsonObjectBuilder{.doc = object.doc, .handle = child};
}

JsonArrayBuilder json_add_array(JsonObjectBuilder object, std::string_view key) {
    yyjson_mut_val* child = yyjson_mut_arr(object.doc);
    add_field(object, key, child);
    return JsonArrayBuilder{.doc = object.doc, .handle = child};
}

void json_push_number(JsonArrayBuilder array, f64 value) {
    add_element(array, yyjson_mut_real(array.doc, value));
}

void json_push_integer(JsonArrayBuilder array, i64 value) {
    add_element(array, yyjson_mut_sint(array.doc, value));
}

void json_push_bool(JsonArrayBuilder array, bool value) {
    add_element(array, yyjson_mut_bool(array.doc, value));
}

void json_push_string(JsonArrayBuilder array, std::string_view value) {
    add_element(array, copy_string(array.doc, value));
}

JsonObjectBuilder json_push_object(JsonArrayBuilder array) {
    yyjson_mut_val* child = yyjson_mut_obj(array.doc);
    add_element(array, child);
    return JsonObjectBuilder{.doc = array.doc, .handle = child};
}

JsonArrayBuilder json_push_array(JsonArrayBuilder array) {
    yyjson_mut_val* child = yyjson_mut_arr(array.doc);
    add_element(array, child);
    return JsonArrayBuilder{.doc = array.doc, .handle = child};
}

core::Result<std::string> write_json(const JsonBuilder& builder) {
    NETSIM_ASSERT(builder.doc != nullptr, "write_json needs a live JsonBuilder");
    yyjson_write_err error{};
    std::size_t length = 0;
    char* text = yyjson_mut_write_opts(builder.doc.get(), WriteFlags, nullptr, &length, &error);
    if (text == nullptr) {
        return core::Error{std::format("could not write JSON: {}", error.msg)};
    }
    std::string result{text, length};
    // yyjson allocated the text with malloc (its default allocator), so it must
    // be released with free.
    std::free(text); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)
    return result;
}

} // namespace engine::data
