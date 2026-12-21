#include "GltfLoader.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace vkeng {
namespace {

// ---------------------------------------------------------------------------
// Minimal JSON DOM + recursive-descent parser (only what glTF needs)
// ---------------------------------------------------------------------------

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Json> array;
    std::vector<std::pair<std::string, Json>> object;

    const Json *find(std::string_view key) const {
        for (const auto &kv : object)
            if (kv.first.size() == key.size() && std::string_view(kv.first) == key) return &kv.second;
        return nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view text) : text_(text) {}

    Json parse() {
        Json value = parseValue(0);
        skipSpace();
        if (pos_ != text_.size()) fail("trailing characters after JSON value");
        return value;
    }

private:
    std::string_view text_;
    size_t pos_ = 0;

    [[noreturn]] void fail(const std::string &message) const {
        throw std::runtime_error("JSON error at byte " + std::to_string(pos_) + ": " + message);
    }
    void skipSpace() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v')
                ++pos_;
            else
                break;
        }
    }
    char peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }
    bool consume(std::string_view literal) {
        if (text_.substr(pos_, literal.size()) == literal) {
            pos_ += literal.size();
            return true;
        }
        return false;
    }

    Json parseValue(int depth) {
        if (depth > 64) fail("nesting too deep");
        skipSpace();
        if (pos_ >= text_.size()) fail("unexpected end of input");
        const char c = text_[pos_];
        if (c == '{') return parseObject(depth);
        if (c == '[') return parseArray(depth);
        if (c == '"') {
            Json j;
            j.type = Json::Type::String;
            j.string = parseString();
            return j;
        }
        if (c == 't') {
            if (!consume("true")) fail("invalid literal");
            Json j;
            j.type = Json::Type::Bool;
            j.boolean = true;
            return j;
        }
        if (c == 'f') {
            if (!consume("false")) fail("invalid literal");
            Json j;
            j.type = Json::Type::Bool;
            j.boolean = false;
            return j;
        }
        if (c == 'n') {
            if (!consume("null")) fail("invalid literal");
            return Json{};
        }
        if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
        fail("unexpected character");
    }

    Json parseObject(int depth) {
        ++pos_; // '{'
        Json j;
        j.type = Json::Type::Object;
        skipSpace();
        if (peek() == '}') {
            ++pos_;
            return j;
        }
        for (;;) {
            skipSpace();
            if (peek() != '"') fail("expected object key");
            std::string key = parseString();
            skipSpace();
            if (peek() != ':') fail("expected ':'");
            ++pos_;
            Json value = parseValue(depth + 1);
            j.object.emplace_back(std::move(key), std::move(value));
            skipSpace();
            const char c = peek();
            if (c == ',') {
                ++pos_;
                continue;
            }
            if (c == '}') {
                ++pos_;
                return j;
            }
            fail("expected ',' or '}'");
        }
    }

    Json parseArray(int depth) {
        ++pos_; // '['
        Json j;
        j.type = Json::Type::Array;
        skipSpace();
        if (peek() == ']') {
            ++pos_;
            return j;
        }
        for (;;) {
            j.array.push_back(parseValue(depth + 1));
            skipSpace();
            const char c = peek();
            if (c == ',') {
                ++pos_;
                continue;
            }
            if (c == ']') {
                ++pos_;
                return j;
            }
            fail("expected ',' or ']'");
        }
    }

    static void appendUtf8(std::string &out, uint32_t cp) {
        if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    uint32_t parseHex4() {
        if (pos_ + 4 > text_.size()) fail("truncated \\u escape");
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_++];
            value <<= 4;
            if (c >= '0' && c <= '9') value |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<uint32_t>(c - 'A' + 10);
            else fail("invalid \\u escape");
        }
        return value;
    }

    std::string parseString() {
        ++pos_; // opening quote
        std::string out;
        for (;;) {
            if (pos_ >= text_.size()) fail("unterminated string");
            const char c = text_[pos_++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20) fail("control character in string");
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= text_.size()) fail("unterminated escape");
            const char e = text_[pos_++];
            switch (e) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                uint32_t cp = parseHex4();
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (pos_ + 2 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u')
                        fail("missing low surrogate");
                    pos_ += 2;
                    const uint32_t low = parseHex4();
                    if (low < 0xDC00u || low > 0xDFFFu) fail("invalid low surrogate");
                    cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    fail("unexpected low surrogate");
                }
                appendUtf8(out, cp);
                break;
            }
            default: fail("unknown escape sequence");
            }
        }
    }

    Json parseNumber() {
        const size_t start = pos_;
        if (peek() == '-') ++pos_;
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        if (peek() == '.') {
            ++pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (peek() == 'e' || peek() == 'E') {
            ++pos_;
            if (peek() == '+' || peek() == '-') ++pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        const std::string token(text_.substr(start, pos_ - start));
        char *end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (!end || *end != '\0') fail("invalid number");
        Json j;
        j.type = Json::Type::Number;
        j.number = value;
        return j;
    }
};

// ---------------------------------------------------------------------------
// JSON field helpers
// ---------------------------------------------------------------------------

const Json *field(const Json &obj, std::string_view key) {
    return obj.type == Json::Type::Object ? obj.find(key) : nullptr;
}

double numberOf(const Json *v, double fallback) {
    return (v && v->type == Json::Type::Number) ? v->number : fallback;
}

int intOf(const Json &v) {
    if (v.type != Json::Type::Number) throw std::runtime_error("expected a JSON number");
    return static_cast<int>(v.number);
}

int intOr(const Json *v, int fallback) {
    return (v && v->type == Json::Type::Number) ? static_cast<int>(v->number) : fallback;
}

std::vector<float> floatList(const Json *v) {
    std::vector<float> out;
    if (v && v->type == Json::Type::Array) {
        out.reserve(v->array.size());
        for (const Json &item : v->array) {
            if (item.type != Json::Type::Number) throw std::runtime_error("expected a list of numbers");
            out.push_back(static_cast<float>(item.number));
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Files and URIs
// ---------------------------------------------------------------------------

std::string readTextFile(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) throw std::runtime_error("cannot read " + path.string());
    return text;
}

std::vector<uint8_t> readBinaryFile(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) throw std::runtime_error("cannot read " + path.string());
    return bytes;
}

std::string percentDecode(std::string_view text) {
    const auto hexDigit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && hexDigit(text[i + 1]) >= 0 && hexDigit(text[i + 2]) >= 0) {
            out.push_back(static_cast<char>(hexDigit(text[i + 1]) * 16 + hexDigit(text[i + 2])));
            i += 2;
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

std::filesystem::path resolveUri(const std::filesystem::path &baseDir, std::string_view uri) {
    std::filesystem::path p(percentDecode(uri));
    return p.is_absolute() ? p : baseDir / p;
}

// ---------------------------------------------------------------------------
// Parsed glTF structures
// ---------------------------------------------------------------------------

struct BufferView {
    int buffer = -1;
    size_t byteOffset = 0;
    size_t byteLength = 0;
    size_t byteStride = 0;
    bool hasStride = false;
};

struct Accessor {
    int bufferView = -1;
    size_t byteOffset = 0;
    size_t count = 0;
    int componentType = 0;
    int components = 0;
    bool normalized = false;
};

struct Material {
    std::string name;
    glm::vec4 baseColor{1.0f};
    int baseColorTexture = -1;
    float alphaCutoff = 0.0f;
    float shininess = 24.0f;
    float specular = 0.12f;
};

struct PrimitiveRef {
    int pos = -1;
    int normal = -1;
    int uv = -1;
    int indices = -1;
    int material = -1;
    int mode = 4;
    std::vector<int> targetPos;
    std::vector<int> targetNormal;
};

struct MeshRef {
    std::string name;
    std::vector<float> weights;
    std::vector<PrimitiveRef> primitives;
};

struct NodeRef {
    int mesh = -1;
    glm::mat4 local{1.0f};
    std::vector<int> children;
    std::vector<float> weights;
    bool hasWeights = false;
};

int componentCount(std::string_view type) {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    return 0;
}

size_t componentSize(int componentType) {
    switch (componentType) {
    case 5120: // BYTE
    case 5121: // UNSIGNED_BYTE
        return 1;
    case 5122: // SHORT
    case 5123: // UNSIGNED_SHORT
        return 2;
    case 5125: // UNSIGNED_INT
    case 5126: // FLOAT
        return 4;
    default:
        return 0;
    }
}

// A validated view of one accessor's elements inside its buffer.
struct AccessorReader {
    const uint8_t *base = nullptr;
    size_t stride = 0;
    size_t count = 0;
    size_t componentSize = 0;
    int componentType = 0;
    int components = 0;
    bool normalized = false;

    const uint8_t *element(size_t i) const { return base + i * stride; }

    double scalar(const uint8_t *p, int component) const {
        const uint8_t *q = p + static_cast<size_t>(component) * componentSize;
        switch (componentType) {
        case 5120: {
            int8_t v = 0;
            std::memcpy(&v, q, 1);
            return normalized ? std::max(static_cast<double>(v) / 127.0, -1.0) : static_cast<double>(v);
        }
        case 5121: {
            uint8_t v = 0;
            std::memcpy(&v, q, 1);
            return normalized ? static_cast<double>(v) / 255.0 : static_cast<double>(v);
        }
        case 5122: {
            int16_t v = 0;
            std::memcpy(&v, q, 2);
            return normalized ? std::max(static_cast<double>(v) / 32767.0, -1.0) : static_cast<double>(v);
        }
        case 5123: {
            uint16_t v = 0;
            std::memcpy(&v, q, 2);
            return normalized ? static_cast<double>(v) / 65535.0 : static_cast<double>(v);
        }
        case 5125: {
            uint32_t v = 0;
            std::memcpy(&v, q, 4);
            return normalized ? static_cast<double>(v) / 4294967295.0 : static_cast<double>(v);
        }
        case 5126: {
            float v = 0.0f;
            std::memcpy(&v, q, 4);
            return static_cast<double>(v);
        }
        default:
            return 0.0;
        }
    }

    glm::vec2 vec2(size_t i) const {
        const uint8_t *p = element(i);
        return glm::vec2(static_cast<float>(scalar(p, 0)), static_cast<float>(scalar(p, 1)));
    }
    glm::vec3 vec3(size_t i) const {
        const uint8_t *p = element(i);
        return glm::vec3(static_cast<float>(scalar(p, 0)), static_cast<float>(scalar(p, 1)),
                         static_cast<float>(scalar(p, 2)));
    }
    uint32_t index(size_t i) const {
        const uint8_t *q = element(i);
        switch (componentType) {
        case 5121: {
            uint8_t v = 0;
            std::memcpy(&v, q, 1);
            return v;
        }
        case 5123: {
            uint16_t v = 0;
            std::memcpy(&v, q, 2);
            return v;
        }
        case 5125: {
            uint32_t v = 0;
            std::memcpy(&v, q, 4);
            return v;
        }
        default:
            throw std::runtime_error("index accessor must use an unsigned integer component type");
        }
    }
};

AccessorReader makeReader(int accessorIndex, const std::vector<Accessor> &accessors,
                          const std::vector<BufferView> &views,
                          const std::vector<std::vector<uint8_t>> &buffers) {
    if (accessorIndex < 0 || static_cast<size_t>(accessorIndex) >= accessors.size())
        throw std::runtime_error("invalid accessor index");
    const Accessor &a = accessors[static_cast<size_t>(accessorIndex)];
    if (a.bufferView < 0) throw std::runtime_error("accessor without a bufferView is not supported");
    if (static_cast<size_t>(a.bufferView) >= views.size())
        throw std::runtime_error("invalid bufferView index");
    const BufferView &v = views[static_cast<size_t>(a.bufferView)];
    if (v.buffer < 0 || static_cast<size_t>(v.buffer) >= buffers.size())
        throw std::runtime_error("invalid buffer index");
    const std::vector<uint8_t> &buf = buffers[static_cast<size_t>(v.buffer)];
    const size_t cs = componentSize(a.componentType);
    if (cs == 0 || a.components <= 0) throw std::runtime_error("unsupported accessor layout");
    const size_t elemSize = cs * static_cast<size_t>(a.components);
    const size_t stride = v.hasStride ? v.byteStride : elemSize;
    if (stride < elemSize) throw std::runtime_error("bufferView byteStride is smaller than the element");
    if (v.byteOffset > buf.size() || v.byteLength > buf.size() - v.byteOffset)
        throw std::runtime_error("bufferView exceeds buffer bounds");
    if (a.byteOffset > v.byteLength) throw std::runtime_error("accessor offset exceeds bufferView");
    if (a.count == 0) throw std::runtime_error("accessor has zero elements");
    if (a.count > 8000000) throw std::runtime_error("accessor element count is unreasonably large");
    const size_t available = v.byteLength - a.byteOffset;
    if (available < elemSize || a.count - 1 > (available - elemSize) / stride)
        throw std::runtime_error("accessor exceeds bufferView bounds");

    AccessorReader r;
    r.base = buf.data() + v.byteOffset + a.byteOffset;
    r.stride = stride;
    r.count = a.count;
    r.componentSize = cs;
    r.componentType = a.componentType;
    r.components = a.components;
    r.normalized = a.normalized;
    return r;
}

} // namespace

bool loadGltf(const std::string &path, GltfModel &model, std::string *error) {
    model = {};
    try {
        const std::filesystem::path gltfPath(path);
        const std::filesystem::path baseDir = gltfPath.parent_path();
        const Json root = JsonParser(readTextFile(gltfPath)).parse();
        if (root.type != Json::Type::Object) throw std::runtime_error("glTF root is not a JSON object");

        // We only accept files whose required feature set we fully implement;
        // optional extensions (e.g. KHR_materials_transmission) are ignored.
        if (const Json *req = field(root, "extensionsRequired"); req && req->type == Json::Type::Array) {
            std::string names;
            for (const Json &n : req->array) {
                if (n.type == Json::Type::String) {
                    if (!names.empty()) names += ", ";
                    names += n.string;
                }
            }
            if (!names.empty())
                throw std::runtime_error("required glTF extensions are not supported: " + names);
        }

        // ---- buffers ----
        std::vector<std::vector<uint8_t>> buffers;
        {
            const Json *arr = field(root, "buffers");
            if (arr && arr->type == Json::Type::Array) {
                buffers.reserve(arr->array.size());
                for (const Json &b : arr->array) {
                    const Json *uri = field(b, "uri");
                    if (!uri || uri->type != Json::Type::String)
                        throw std::runtime_error("buffer without an external uri");
                    if (uri->string.rfind("data:", 0) == 0)
                        throw std::runtime_error("data: buffer URIs are not supported");
                    const auto bufferPath = resolveUri(baseDir, uri->string);
                    buffers.push_back(readBinaryFile(bufferPath));
                    const double declared = numberOf(field(b, "byteLength"), 0.0);
                    if (declared > 0.0 && static_cast<double>(buffers.back().size()) < declared)
                        throw std::runtime_error("buffer is shorter than its declared byteLength: " +
                                                 bufferPath.string());
                }
            }
        }

        // ---- bufferViews ----
        std::vector<BufferView> views;
        if (const Json *arr = field(root, "bufferViews"); arr && arr->type == Json::Type::Array) {
            views.reserve(arr->array.size());
            for (const Json &bv : arr->array) {
                BufferView v;
                v.buffer = intOr(field(bv, "buffer"), -1);
                v.byteOffset = static_cast<size_t>(std::max(0.0, numberOf(field(bv, "byteOffset"), 0.0)));
                v.byteLength = static_cast<size_t>(std::max(0.0, numberOf(field(bv, "byteLength"), 0.0)));
                if (const Json *stride = field(bv, "byteStride");
                    stride && stride->type == Json::Type::Number && stride->number > 0.0) {
                    v.hasStride = true;
                    v.byteStride = static_cast<size_t>(stride->number);
                }
                views.push_back(v);
            }
        }

        // ---- accessors ----
        std::vector<Accessor> accessors;
        if (const Json *arr = field(root, "accessors"); arr && arr->type == Json::Type::Array) {
            accessors.reserve(arr->array.size());
            for (const Json &aj : arr->array) {
                Accessor a;
                a.bufferView = intOr(field(aj, "bufferView"), -1);
                a.byteOffset = static_cast<size_t>(std::max(0.0, numberOf(field(aj, "byteOffset"), 0.0)));
                a.count = static_cast<size_t>(std::max(0.0, numberOf(field(aj, "count"), 0.0)));
                a.componentType = intOr(field(aj, "componentType"), 0);
                if (const Json *type = field(aj, "type"); type && type->type == Json::Type::String)
                    a.components = componentCount(type->string);
                if (const Json *norm = field(aj, "normalized"); norm && norm->type == Json::Type::Bool)
                    a.normalized = norm->boolean;
                if (field(aj, "sparse")) throw std::runtime_error("sparse accessors are not supported");
                accessors.push_back(a);
            }
        }

        // ---- materials ----
        std::vector<Material> materials;
        if (const Json *arr = field(root, "materials"); arr && arr->type == Json::Type::Array) {
            materials.reserve(arr->array.size());
            for (const Json &mj : arr->array) {
                Material m;
                if (const Json *n = field(mj, "name"); n && n->type == Json::Type::String) m.name = n->string;
                float roughness = 1.0f;
                float metallic = 1.0f;
                const Json *pbr = field(mj, "pbrMetallicRoughness");
                if (pbr && pbr->type == Json::Type::Object) {
                    if (const Json *factor = field(*pbr, "baseColorFactor");
                        factor && factor->type == Json::Type::Array && factor->array.size() == 4) {
                        for (int i = 0; i < 4; ++i) {
                            if (factor->array[static_cast<size_t>(i)].type != Json::Type::Number)
                                throw std::runtime_error("baseColorFactor must contain numbers");
                            m.baseColor[i] = static_cast<float>(factor->array[static_cast<size_t>(i)].number);
                        }
                    }
                    if (const Json *tex = field(*pbr, "baseColorTexture"); tex && tex->type == Json::Type::Object)
                        m.baseColorTexture = intOr(field(*tex, "index"), -1);
                    roughness = static_cast<float>(numberOf(field(*pbr, "roughnessFactor"), 1.0));
                    metallic = static_cast<float>(numberOf(field(*pbr, "metallicFactor"), 1.0));
                }
                const Json *alpha = field(mj, "alphaMode");
                const std::string_view alphaMode =
                    (alpha && alpha->type == Json::Type::String) ? std::string_view(alpha->string)
                                                                 : std::string_view("OPAQUE");
                if (alphaMode == "MASK") {
                    m.alphaCutoff = static_cast<float>(numberOf(field(mj, "alphaCutoff"), 0.5));
                } else if (alphaMode == "BLEND") {
                    std::cerr << "[gltf] " << path << ": alphaMode BLEND is rendered opaque\n";
                }
                // The forward renderer is Blinn-Phong, not PBR. Map the PBR
                // roughness/metallic factors onto a sensible highlight response.
                roughness = std::clamp(roughness, 0.0f, 1.0f);
                metallic = std::clamp(metallic, 0.0f, 1.0f);
                m.shininess = 24.0f + (1.0f - roughness) * 56.0f;
                m.specular = 0.12f + (1.0f - roughness) * 0.26f + metallic * 0.10f;
                materials.push_back(std::move(m));
            }
        }

        // ---- textures and images (base color only) ----
        std::vector<int> textureSource;
        if (const Json *arr = field(root, "textures"); arr && arr->type == Json::Type::Array) {
            textureSource.reserve(arr->array.size());
            for (const Json &tj : arr->array)
                textureSource.push_back(intOr(field(tj, "source"), -1));
        }
        std::vector<std::string> imagePaths;
        if (const Json *arr = field(root, "images"); arr && arr->type == Json::Type::Array) {
            imagePaths.reserve(arr->array.size());
            for (const Json &ij : arr->array) {
                std::string resolved;
                const Json *uri = field(ij, "uri");
                if (uri && uri->type == Json::Type::String && uri->string.rfind("data:", 0) != 0) {
                    resolved = resolveUri(baseDir, uri->string).string();
                } else {
                    std::cerr << "[gltf] " << path
                              << ": embedded or data-URI images are not supported; texture skipped\n";
                }
                imagePaths.push_back(std::move(resolved));
            }
        }
        const auto texturePathFor = [&](int materialIndex) -> std::string {
            if (materialIndex < 0 || static_cast<size_t>(materialIndex) >= materials.size()) return {};
            const int tex = materials[static_cast<size_t>(materialIndex)].baseColorTexture;
            if (tex < 0 || static_cast<size_t>(tex) >= textureSource.size()) return {};
            const int img = textureSource[static_cast<size_t>(tex)];
            if (img < 0 || static_cast<size_t>(img) >= imagePaths.size()) return {};
            return imagePaths[static_cast<size_t>(img)];
        };

        // ---- meshes ----
        std::vector<MeshRef> meshes;
        if (const Json *arr = field(root, "meshes"); arr && arr->type == Json::Type::Array) {
            meshes.reserve(arr->array.size());
            for (const Json &mj : arr->array) {
                MeshRef mesh;
                if (const Json *n = field(mj, "name"); n && n->type == Json::Type::String) mesh.name = n->string;
                mesh.weights = floatList(field(mj, "weights"));
                const Json *prims = field(mj, "primitives");
                if (!prims || prims->type != Json::Type::Array)
                    throw std::runtime_error("mesh without a primitives array");
                for (const Json &pj : prims->array) {
                    PrimitiveRef p;
                    p.mode = intOr(field(pj, "mode"), 4);
                    const Json *attrs = field(pj, "attributes");
                    if (!attrs || attrs->type != Json::Type::Object)
                        throw std::runtime_error("primitive without attributes");
                    const auto attr = [&](const Json &obj, std::string_view name) -> int {
                        const Json *a = field(obj, name);
                        return a ? intOr(a, -1) : -1;
                    };
                    p.pos = attr(*attrs, "POSITION");
                    p.normal = attr(*attrs, "NORMAL");
                    p.uv = attr(*attrs, "TEXCOORD_0");
                    p.indices = intOr(field(pj, "indices"), -1);
                    p.material = intOr(field(pj, "material"), -1);
                    if (const Json *targets = field(pj, "targets"); targets && targets->type == Json::Type::Array) {
                        for (const Json &tj : targets->array) {
                            if (tj.type != Json::Type::Object)
                                throw std::runtime_error("morph target must be an object");
                            p.targetPos.push_back(attr(tj, "POSITION"));
                            p.targetNormal.push_back(attr(tj, "NORMAL"));
                        }
                    }
                    mesh.primitives.push_back(std::move(p));
                }
                meshes.push_back(std::move(mesh));
            }
        }

        // ---- nodes ----
        std::vector<NodeRef> nodes;
        if (const Json *arr = field(root, "nodes"); arr && arr->type == Json::Type::Array) {
            nodes.reserve(arr->array.size());
            for (const Json &nj : arr->array) {
                NodeRef n;
                n.mesh = intOr(field(nj, "mesh"), -1);
                if (const Json *ch = field(nj, "children"); ch && ch->type == Json::Type::Array) {
                    for (const Json &c : ch->array) n.children.push_back(intOf(c));
                }
                if (const Json *w = field(nj, "weights"); w && w->type == Json::Type::Array) {
                    n.weights = floatList(w);
                    n.hasWeights = true;
                }
                const auto readVec3 = [&](const Json *v, glm::vec3 fallback) -> glm::vec3 {
                    if (!v || v->type != Json::Type::Array || v->array.size() != 3) return fallback;
                    for (const Json &x : v->array)
                        if (x.type != Json::Type::Number) throw std::runtime_error("node vector must contain numbers");
                    return glm::vec3(static_cast<float>(v->array[0].number),
                                     static_cast<float>(v->array[1].number),
                                     static_cast<float>(v->array[2].number));
                };
                const Json *mat = field(nj, "matrix");
                if (mat && mat->type == Json::Type::Array && mat->array.size() == 16) {
                    glm::mat4 m(1.0f);
                    for (size_t c = 0; c < 4; ++c) {
                        for (size_t r = 0; r < 4; ++r) {
                            const Json &x = mat->array[c * 4 + r];
                            if (x.type != Json::Type::Number)
                                throw std::runtime_error("node matrix must contain numbers");
                            m[static_cast<glm::length_t>(c)][static_cast<glm::length_t>(r)] =
                                static_cast<float>(x.number);
                        }
                    }
                    n.local = m;
                } else {
                    const glm::vec3 translation = readVec3(field(nj, "translation"), glm::vec3(0.0f));
                    const glm::vec3 scale = readVec3(field(nj, "scale"), glm::vec3(1.0f));
                    glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f); // w, x, y, z
                    if (const Json *r = field(nj, "rotation");
                        r && r->type == Json::Type::Array && r->array.size() == 4) {
                        for (const Json &x : r->array)
                            if (x.type != Json::Type::Number)
                                throw std::runtime_error("node rotation must contain numbers");
                        rotation = glm::quat(static_cast<float>(r->array[3].number),
                                             static_cast<float>(r->array[0].number),
                                             static_cast<float>(r->array[1].number),
                                             static_cast<float>(r->array[2].number));
                        const float len2 = rotation.w * rotation.w + rotation.x * rotation.x +
                                           rotation.y * rotation.y + rotation.z * rotation.z;
                        if (len2 > 1e-12f) {
                            const float invLen = 1.0f / std::sqrt(len2);
                            rotation.w *= invLen;
                            rotation.x *= invLen;
                            rotation.y *= invLen;
                            rotation.z *= invLen;
                        } else {
                            rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
                        }
                    }
                    n.local = glm::translate(glm::mat4(1.0f), translation) *
                              glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale);
                }
                nodes.push_back(std::move(n));
            }
        }

        // ---- scene roots ----
        std::vector<int> roots;
        if (const Json *scenes = field(root, "scenes"); scenes && scenes->type == Json::Type::Array) {
            const int sceneIndex = intOr(field(root, "scene"), 0);
            if (sceneIndex < 0 || static_cast<size_t>(sceneIndex) >= scenes->array.size())
                throw std::runtime_error("invalid scene index");
            const Json *sceneNodes = field(scenes->array[static_cast<size_t>(sceneIndex)], "nodes");
            if (sceneNodes && sceneNodes->type == Json::Type::Array)
                for (const Json &r : sceneNodes->array) roots.push_back(intOf(r));
        } else {
            for (size_t i = 0; i < nodes.size(); ++i) roots.push_back(static_cast<int>(i));
        }

        // ---- bake geometry ----
        GltfModel result;

        const auto emitMesh = [&](const NodeRef &node, const MeshRef &mesh, const glm::mat4 &world) {
            const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(world)));
            const std::vector<float> &weights = node.hasWeights ? node.weights : mesh.weights;

            for (const PrimitiveRef &prim : mesh.primitives) {
                if (prim.mode != 4) {
                    std::cerr << "[gltf] " << path << ": skipping non-triangle primitive (mode " << prim.mode
                              << ")\n";
                    continue;
                }
                if (prim.pos < 0) throw std::runtime_error("primitive without POSITION attribute");
                const AccessorReader pos = makeReader(prim.pos, accessors, views, buffers);
                if (pos.components != 3) throw std::runtime_error("POSITION accessor must be VEC3");
                const size_t count = pos.count;

                AccessorReader nrm;
                const bool hasNormals = prim.normal >= 0;
                if (hasNormals) {
                    nrm = makeReader(prim.normal, accessors, views, buffers);
                    if (nrm.count != count || nrm.components != 3)
                        throw std::runtime_error("NORMAL accessor does not match POSITION");
                }
                AccessorReader uv;
                const bool hasUv = prim.uv >= 0;
                if (hasUv) {
                    uv = makeReader(prim.uv, accessors, views, buffers);
                    if (uv.count != count || uv.components != 2)
                        throw std::runtime_error("TEXCOORD_0 accessor does not match POSITION");
                }

                struct Morph {
                    AccessorReader pos;
                    AccessorReader nrm;
                    bool hasPos = false;
                    bool hasNrm = false;
                    float weight = 0.0f;
                };
                std::vector<Morph> morphs;
                for (size_t k = 0; k < prim.targetPos.size(); ++k) {
                    const float w = k < weights.size() ? weights[k] : 0.0f;
                    if (w == 0.0f) continue;
                    Morph m;
                    m.weight = w;
                    if (prim.targetPos[k] >= 0) {
                        m.pos = makeReader(prim.targetPos[k], accessors, views, buffers);
                        if (m.pos.count != count || m.pos.components != 3)
                            throw std::runtime_error("morph POSITION accessor does not match POSITION");
                        m.hasPos = true;
                    }
                    if (k < prim.targetNormal.size() && prim.targetNormal[k] >= 0) {
                        m.nrm = makeReader(prim.targetNormal[k], accessors, views, buffers);
                        if (m.nrm.count != count || m.nrm.components != 3)
                            throw std::runtime_error("morph NORMAL accessor does not match POSITION");
                        m.hasNrm = true;
                    }
                    if (m.hasPos || m.hasNrm) morphs.push_back(m);
                }

                GltfPrimitive out;
                if (prim.material >= 0) {
                    if (static_cast<size_t>(prim.material) >= materials.size())
                        throw std::runtime_error("invalid material index");
                    const Material &m = materials[static_cast<size_t>(prim.material)];
                    out.baseColor = m.baseColor;
                    out.alphaCutoff = m.alphaCutoff;
                    out.shininess = m.shininess;
                    out.specular = m.specular;
                    out.texturePath = texturePathFor(prim.material);
                    out.name = !m.name.empty() ? m.name : mesh.name;
                } else {
                    out.name = mesh.name;
                }

                out.vertices.resize(count);
                for (size_t i = 0; i < count; ++i) {
                    glm::vec3 p = pos.vec3(i);
                    for (const Morph &m : morphs)
                        if (m.hasPos) p += m.weight * m.pos.vec3(i);
                    const glm::vec4 worldPos = world * glm::vec4(p, 1.0f);
                    Vertex &v = out.vertices[i];
                    v.pos = glm::vec3(worldPos);
                    if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z))
                        throw std::runtime_error("non-finite vertex position");
                    if (hasNormals) {
                        glm::vec3 n = nrm.vec3(i);
                        for (const Morph &m : morphs)
                            if (m.hasNrm) n += m.weight * m.nrm.vec3(i);
                        v.normal = normalMatrix * n;
                    } else {
                        v.normal = glm::vec3(0.0f);
                    }
                    v.uv = hasUv ? uv.vec2(i) : glm::vec2(0.0f);
                    v.tint = glm::vec3(1.0f);
                }

                std::vector<uint32_t> indices;
                if (prim.indices >= 0) {
                    const AccessorReader idx = makeReader(prim.indices, accessors, views, buffers);
                    if (idx.components != 1)
                        throw std::runtime_error("index accessor must have SCALAR type");
                    indices.resize(idx.count);
                    for (size_t i = 0; i < idx.count; ++i) {
                        const uint32_t value = idx.index(i);
                        if (value >= count) throw std::runtime_error("index out of range");
                        indices[i] = value;
                    }
                } else {
                    indices.resize(count);
                    for (size_t i = 0; i < count; ++i) indices[i] = static_cast<uint32_t>(i);
                }
                if (indices.size() % 3 != 0)
                    throw std::runtime_error("triangle primitive index count is not a multiple of 3");
                if (indices.empty()) continue; // nothing to draw

                // Normalize supplied normals; build area-weighted geometric
                // normals if they are missing or if any normal is degenerate.
                bool needFallback = !hasNormals;
                for (Vertex &v : out.vertices) {
                    const float len2 = glm::dot(v.normal, v.normal);
                    if (std::isfinite(len2) && len2 > 1e-12f) {
                        v.normal /= std::sqrt(len2);
                    } else {
                        v.normal = glm::vec3(0.0f);
                        needFallback = true;
                    }
                }
                if (needFallback) {
                    std::vector<glm::vec3> accumulated(count, glm::vec3(0.0f));
                    for (size_t t = 0; t + 2 < indices.size(); t += 3) {
                        const uint32_t a = indices[t], b = indices[t + 1], c = indices[t + 2];
                        const glm::vec3 face = glm::cross(out.vertices[b].pos - out.vertices[a].pos,
                                                          out.vertices[c].pos - out.vertices[a].pos);
                        accumulated[a] += face;
                        accumulated[b] += face;
                        accumulated[c] += face;
                    }
                    for (size_t i = 0; i < count; ++i) {
                        if (glm::dot(out.vertices[i].normal, out.vertices[i].normal) > 0.5f) continue;
                        const float len2 = glm::dot(accumulated[i], accumulated[i]);
                        out.vertices[i].normal =
                            len2 > 1e-12f ? accumulated[i] / std::sqrt(len2) : glm::vec3(0.0f, 1.0f, 0.0f);
                    }
                }

                if (out.name.empty()) out.name = "primitive";
                out.indices = std::move(indices);
                result.primitives.push_back(std::move(out));
            }
        };

        std::vector<uint8_t> active(nodes.size(), 0);
        const auto visit = [&](const auto &self, int nodeIndex, const glm::mat4 &parent, int depth) -> void {
            if (depth > 64) throw std::runtime_error("node hierarchy is too deep");
            if (nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= nodes.size())
                throw std::runtime_error("invalid node index");
            const size_t ni = static_cast<size_t>(nodeIndex);
            if (active[ni]) throw std::runtime_error("node hierarchy contains a cycle");
            active[ni] = 1;
            const NodeRef &node = nodes[ni];
            const glm::mat4 world = parent * node.local;
            if (node.mesh >= 0) {
                if (static_cast<size_t>(node.mesh) >= meshes.size())
                    throw std::runtime_error("invalid mesh index");
                emitMesh(node, meshes[static_cast<size_t>(node.mesh)], world);
            }
            for (const int child : node.children) self(self, child, world, depth + 1);
            active[ni] = 0;
        };
        for (const int rootIndex : roots) visit(visit, rootIndex, glm::mat4(1.0f), 0);

        if (result.primitives.empty()) throw std::runtime_error("no triangle primitives found");

        size_t vertexCount = 0, triangleCount = 0;
        for (const GltfPrimitive &p : result.primitives) {
            vertexCount += p.vertices.size();
            triangleCount += p.indices.size() / 3;
        }
        std::cout << "[gltf] " << path << ": " << result.primitives.size() << " primitive(s), "
                  << vertexCount << " vertices, " << triangleCount << " triangles\n";
        model = std::move(result);
        return true;
    } catch (const std::exception &e) {
        model = {};
        if (error) *error = e.what();
        std::cerr << "[gltf] failed to load '" << path << "': " << e.what() << "\n";
        return false;
    }
}

} // namespace vkeng
