#include "panel_protocol.h"

#include "cJSON.h"
#include <cstring>
#include <memory>

namespace {
/** Match ASCII alphanumerics without locale-dependent character classes. */
bool alnum(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/** Uppercase an ASCII letter without locale dependencies. */
char ascii_upper(char c) {
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - ('a' - 'A')) : c;
}

/** Check whether character belongs to the unambiguous pairing code alphabet. */
bool pairing_char(char c) {
    constexpr char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    return c != '\0' && std::strchr(alphabet, c) != nullptr;
}

/** Limit JSON nesting before the recursive cJSON parser runs. */
bool bounded_depth(const char *body) {
    if (!body) return false;
    unsigned depth = 0;
    bool quoted = false;
    bool escaped = false;
    for (const char *p = body; *p; ++p) {
        if (quoted) {
            if (!escaped && *p == '"') quoted = false;
            escaped = !escaped && *p == '\\';
        } else if (*p == '"') {
            quoted = true;
        } else if (*p == '[' || *p == '{') {
            if (++depth > 8) return false;
        } else if (*p == ']' || *p == '}') {
            if (depth == 0) return false;
            --depth;
        }
    }
    return depth == 0 && !quoted;
}

using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

/** Parse a JSON object, rejecting trailing data and non-object roots. */
Json parse(const char *body) {
    Json root(nullptr, cJSON_Delete);
    if (bounded_depth(body)) {
        root.reset(cJSON_ParseWithLengthOpts(body, std::strlen(body) + 1, nullptr, true));
        if (!cJSON_IsObject(root.get())) root.reset();
    }
    return root;
}

/** Read a string field, returning nullptr for missing or non-string values. */
const char *value(const cJSON *object, const char *key) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, key));
}

/** Copy a UTF-8 display string without cutting through a multibyte sequence. */
template <size_t Size>
void text(char (&out)[Size], const char *in) {
    if (!in) {
        out[0] = '\0';
        return;
    }
    size_t length = strnlen(in, Size - 1);
    while (length && (static_cast<unsigned char>(in[length]) & 0xC0) == 0x80) --length;
    std::memcpy(out, in, length);
    out[length] = '\0';
}

/** Decode one entity, preserving unavailable state as an empty string. */
bool entity(const cJSON *node, PanelEntity &out) {
    if (!cJSON_IsObject(node)) return false;
    const char *id = value(node, "id");
    if (!id || !*id || std::strlen(id) >= sizeof(out.id)) return false;
    text(out.id, id);
    text(out.name, value(node, "name"));
    if (!out.name[0]) text(out.name, id);
    text(out.state, value(node, "state"));
    text(out.unit, value(node, "unit"));
    return true;
}
} // namespace

bool panel_normalize_origin(const char *url, char *out, size_t capacity) {
    if (!url || !out || capacity == 0) return false;
    while (*url == ' ' || *url == '\t') ++url;

    const char *scheme = nullptr;
    size_t scheme_len = 0;
    if (std::strncmp(url, "https://", 8) == 0) {
        scheme = "https://";
        scheme_len = 8;
    } else if (std::strncmp(url, "http://", 7) == 0) {
        scheme = "http://";
        scheme_len = 7;
    } else {
        return false;
    }

    const char *p = url + scheme_len;
    if (!alnum(static_cast<unsigned char>(*p))) return false;
    while (alnum(static_cast<unsigned char>(*p)) || *p == '-' || *p == '.') ++p;
    if (!alnum(static_cast<unsigned char>(p[-1]))) return false;

    if (*p == ':') {
        unsigned port = 0;
        ++p;
        if (*p < '0' || *p > '9') return false;
        while (*p >= '0' && *p <= '9' && port <= 65535) {
            port = port * 10 + static_cast<unsigned>(*p++ - '0');
        }
        if (port == 0 || port > 65535) return false;
    }

    const size_t length = static_cast<size_t>(p - url);
    if (*p == '/') ++p;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p != '\0' || length >= capacity || !scheme) return false;

    std::memcpy(out, url, length);
    out[length] = '\0';
    return true;
}

bool panel_normalize_pairing_code(const char *code, char *out, size_t capacity) {
    if (!code || !out || capacity < 9) return false;
    size_t len = 0;
    for (const char *p = code; *p; ++p) {
        if (*p == '-' || *p == ' ' || *p == '\t') continue;
        const char up = ascii_upper(*p);
        if (!pairing_char(up) || len >= 8) return false;
        out[len++] = up;
    }
    if (len != 8) return false;
    out[len] = '\0';
    return true;
}

bool panel_valid_secret(const char *text_in, size_t minimum, size_t maximum) {
    if (!text_in) return false;
    const size_t length = strnlen(text_in, maximum + 1);
    if (length < minimum || length > maximum) return false;
    for (size_t i = 0; i < length; ++i) {
        const auto c = static_cast<unsigned char>(text_in[i]);
        if (!alnum(c) && text_in[i] != '-' && text_in[i] != '_') return false;
    }
    return true;
}

bool panel_parse_profiles(const char *body, char *session, size_t capacity, PanelSnapshot &out) {
    const Json root = parse(body);
    if (!root || !session || capacity < 17) return false;
    const char *temporary_key = value(root.get(), "session");
    const cJSON *profiles = cJSON_GetObjectItemCaseSensitive(root.get(), "profiles");
    if (!panel_valid_secret(temporary_key, 16, capacity - 1) || !cJSON_IsArray(profiles)) return false;

    out.profile_count = 0;
    const cJSON *node = nullptr;
    cJSON_ArrayForEach(node, profiles) {
        if (out.profile_count == sizeof(out.profiles) / sizeof(*out.profiles)) break;
        auto &profile = out.profiles[out.profile_count];
        const char *id = value(node, "id");
        if (!panel_valid_secret(id, 1, sizeof(profile.id) - 1)) continue;
        text(profile.id, id);
        text(profile.name, value(node, "name"));
        text(profile.area, value(node, "area"));
        ++out.profile_count;
    }
    std::strcpy(session, temporary_key);
    return true;
}

bool panel_parse_token(const char *body, char *token, size_t capacity) {
    const Json root = parse(body);
    if (!root || !token || capacity < 23) return false;
    const char *secret = value(root.get(), "token");
    if (!panel_valid_secret(secret, 22, capacity - 1)) return false;
    std::strcpy(token, secret);
    return true;
}

bool panel_parse_dashboard(const char *body, PanelSnapshot &out) {
    const Json root = parse(body);
    if (!root) return false;
    const char *name = value(root.get(), "name");
    const char *area = value(root.get(), "area");
    if (!name || !area) return false;

    text(out.display_name, name);
    text(out.area, area);

    const cJSON *media = cJSON_GetObjectItemCaseSensitive(root.get(), "media_player");
    out.media_player = {};
    out.media_player.volume = -1;
    out.has_media_player = entity(media, out.media_player.base);
    if (out.has_media_player) {
        text(out.media_player.title, value(media, "title"));
        text(out.media_player.artist, value(media, "artist"));
        const cJSON *vol = cJSON_GetObjectItemCaseSensitive(media, "volume");
        if (cJSON_IsNumber(vol) && vol->valueint >= 0 && vol->valueint <= 100) {
            out.media_player.volume = static_cast<int8_t>(vol->valueint);
        }
    }

    out.entity_count = 0;
    constexpr struct {
        const char *key;
        PanelGroup group;
    } groups[] = {
        {"widgets", PanelGroup::Widget},
        {"lights", PanelGroup::Light},
        {"switches", PanelGroup::Switch},
        {"devices", PanelGroup::Device},
    };
    for (const auto &group : groups) {
        const cJSON *list = cJSON_GetObjectItemCaseSensitive(root.get(), group.key);
        if (!cJSON_IsArray(list)) return false;
        const cJSON *node = nullptr;
        cJSON_ArrayForEach(node, list) {
            if (out.entity_count == sizeof(out.entities) / sizeof(*out.entities)) break;
            if (entity(node, out.entities[out.entity_count])) {
                out.groups[out.entity_count++] = group.group;
            }
        }
    }
    return true;
}
