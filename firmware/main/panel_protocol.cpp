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

/** Read a boolean field, returning false when missing or non-boolean. */
bool flag(const cJSON *object, const char *key) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(object, key));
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

/** Decode one entity, including optional light capabilities and state attributes. */
bool entity(const cJSON *node, PanelEntity &out) {
    if (!cJSON_IsObject(node)) return false;
    const char *id = value(node, "id");
    if (!id || !*id || std::strlen(id) >= sizeof(out.id)) return false;
    out = {};
    out.brightness = -1;
    text(out.id, id);
    text(out.name, value(node, "name"));
    if (!out.name[0]) text(out.name, id);
    text(out.state, value(node, "state"));
    text(out.unit, value(node, "unit"));
    text(out.scope, value(node, "scope"));

    if (flag(node, "can_dim")) out.light_caps |= LIGHT_CAP_DIM;
    if (flag(node, "can_ct")) out.light_caps |= LIGHT_CAP_CT;
    if (flag(node, "can_color")) out.light_caps |= LIGHT_CAP_COLOR;
    out.color_active = flag(node, "color_active");

    const cJSON *bri = cJSON_GetObjectItemCaseSensitive(node, "brightness");
    if (cJSON_IsNumber(bri) && bri->valueint >= 0 && bri->valueint <= 100) {
        out.brightness = static_cast<int8_t>(bri->valueint);
    }
    const cJSON *k = cJSON_GetObjectItemCaseSensitive(node, "kelvin");
    if (cJSON_IsNumber(k) && k->valueint > 0 && k->valueint <= 20000) {
        out.kelvin = static_cast<uint16_t>(k->valueint);
    }
    const cJSON *min_k = cJSON_GetObjectItemCaseSensitive(node, "min_kelvin");
    const cJSON *max_k = cJSON_GetObjectItemCaseSensitive(node, "max_kelvin");
    if (cJSON_IsNumber(min_k) && cJSON_IsNumber(max_k) &&
        min_k->valueint >= 1000 && max_k->valueint > min_k->valueint && max_k->valueint <= 20000) {
        out.min_kelvin = static_cast<uint16_t>(min_k->valueint);
        out.max_kelvin = static_cast<uint16_t>(max_k->valueint);
    }
    const cJSON *rgb = cJSON_GetObjectItemCaseSensitive(node, "rgb");
    if (cJSON_IsArray(rgb) && cJSON_GetArraySize(rgb) == 3) {
        const cJSON *r = cJSON_GetArrayItem(rgb, 0);
        const cJSON *g = cJSON_GetArrayItem(rgb, 1);
        const cJSON *b = cJSON_GetArrayItem(rgb, 2);
        if (cJSON_IsNumber(r) && cJSON_IsNumber(g) && cJSON_IsNumber(b)) {
            out.rgb[0] = static_cast<uint8_t>(r->valueint & 0xFF);
            out.rgb[1] = static_cast<uint8_t>(g->valueint & 0xFF);
            out.rgb[2] = static_cast<uint8_t>(b->valueint & 0xFF);
            out.has_rgb = true;
        }
    }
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
    auto parse_player = [](const cJSON *node, PanelMediaPlayer &mp) -> bool {
        mp = {};
        mp.volume = -1;
        if (!entity(node, mp.base)) return false;
        text(mp.title, value(node, "title"));
        text(mp.artist, value(node, "artist"));
        text(mp.art, value(node, "art"));
        const cJSON *vol = cJSON_GetObjectItemCaseSensitive(node, "volume");
        if (cJSON_IsNumber(vol) && vol->valueint >= 0 && vol->valueint <= 100) {
            mp.volume = static_cast<int8_t>(vol->valueint);
        }
        mp.muted = flag(node, "muted");
        mp.is_default = flag(node, "is_default");
        mp.spotify_capable = flag(node, "spotify_capable");
        return true;
    };
    out.has_media_player = parse_player(media, out.media_player);

    out.has_active_media = false;
    out.active_media = {};
    out.active_media.volume = -1;
    out.media_player_count = 0;
    out.spotify_ready = false;
    out.spotify_message[0] = '\0';
    const cJSON *media_obj = cJSON_GetObjectItemCaseSensitive(root.get(), "media");
    if (cJSON_IsObject(media_obj)) {
        out.spotify_ready = flag(media_obj, "spotify_ready");
        text(out.spotify_message, value(media_obj, "spotify_message"));
        const cJSON *act = cJSON_GetObjectItemCaseSensitive(media_obj, "active_player");
        out.has_active_media = parse_player(act, out.active_media);
        const cJSON *plist = cJSON_GetObjectItemCaseSensitive(media_obj, "players");
        if (cJSON_IsArray(plist)) {
            const cJSON *node = nullptr;
            cJSON_ArrayForEach(node, plist) {
                if (out.media_player_count == 16) break;
                if (parse_player(node, out.media_players[out.media_player_count])) {
                    ++out.media_player_count;
                }
            }
        }
    }

    out.entity_count = 0;
    constexpr struct {
        const char *key;
        PanelGroup group;
        bool required;
    } groups[] = {
        {"widgets", PanelGroup::Widget, true},
        {"scenes", PanelGroup::Scene, false},
        {"lights", PanelGroup::Light, true},
        {"switches", PanelGroup::Switch, true},
        {"devices", PanelGroup::Device, true},
    };
    for (const auto &group : groups) {
        const cJSON *list = cJSON_GetObjectItemCaseSensitive(root.get(), group.key);
        if (!cJSON_IsArray(list)) {
            if (group.required) return false;
            continue;
        }
        const cJSON *node = nullptr;
        cJSON_ArrayForEach(node, list) {
            if (out.entity_count == sizeof(out.entities) / sizeof(*out.entities)) break;
            if (entity(node, out.entities[out.entity_count])) {
                out.groups[out.entity_count++] = group.group;
            }
        }
    }

    // Optional Energy section (2-6 circles, layout, stats, flow, and up to 8 devices).
    out.energy = {};
    std::strcpy(out.energy.layout, "auto");
    const cJSON *energy = cJSON_GetObjectItemCaseSensitive(root.get(), "energy");
    if (cJSON_IsObject(energy)) {
        const char *layout = value(energy, "layout");
        if (layout && layout[0]) text(out.energy.layout, layout);

        const cJSON *circles = cJSON_GetObjectItemCaseSensitive(energy, "circles");
        if (cJSON_IsArray(circles)) {
            const cJSON *node = nullptr;
            cJSON_ArrayForEach(node, circles) {
                if (out.energy.circle_count == 6) break;
                if (entity(node, out.energy.circles[out.energy.circle_count])) {
                    ++out.energy.circle_count;
                }
            }
        }

        const cJSON *stats = cJSON_GetObjectItemCaseSensitive(energy, "stats");
        if (cJSON_IsArray(stats)) {
            const cJSON *node = nullptr;
            cJSON_ArrayForEach(node, stats) {
                if (out.energy.stat_count == 4) break;
                if (entity(node, out.energy.stats[out.energy.stat_count])) {
                    ++out.energy.stat_count;
                }
            }
        }

        const cJSON *devices = cJSON_GetObjectItemCaseSensitive(energy, "devices");
        if (cJSON_IsArray(devices)) {
            const cJSON *node = nullptr;
            cJSON_ArrayForEach(node, devices) {
                if (out.energy.device_count == 20) break;
                const size_t idx = out.energy.device_count;
                if (entity(node, out.energy.devices[idx])) {
                    out.energy.device_favorite[idx] = flag(node, "favorite");
                    ++out.energy.device_count;
                }
            }
        }

        const cJSON *flow = cJSON_GetObjectItemCaseSensitive(energy, "flow");
        std::strcpy(out.energy.flow.period, "day");
        if (cJSON_IsObject(flow)) {
            const char *per = value(flow, "period");
            if (per && per[0]) text(out.energy.flow.period, per);
            auto read_num = [&](const char *key, bool &has_out, float &val_out) {
                const cJSON *item = cJSON_GetObjectItemCaseSensitive(flow, key);
                if (cJSON_IsNumber(item)) {
                    has_out = true;
                    val_out = static_cast<float>(item->valuedouble);
                }
            };
            read_num("grid_w", out.energy.flow.has_grid_w, out.energy.flow.grid_w);
            read_num("solar_w", out.energy.flow.has_solar_w, out.energy.flow.solar_w);
            read_num("home_w", out.energy.flow.has_home_w, out.energy.flow.home_w);
            read_num("grid_kwh", out.energy.flow.has_grid_kwh, out.energy.flow.grid_kwh);
            read_num("solar_kwh", out.energy.flow.has_solar_kwh, out.energy.flow.solar_kwh);
            read_num("return_kwh", out.energy.flow.has_return_kwh, out.energy.flow.return_kwh);
            read_num("solar_to_home_kwh", out.energy.flow.has_solar_to_home_kwh, out.energy.flow.solar_to_home_kwh);
            read_num("solar_to_grid_kwh", out.energy.flow.has_solar_to_grid_kwh, out.energy.flow.solar_to_grid_kwh);
            read_num("home_kwh", out.energy.flow.has_home_kwh, out.energy.flow.home_kwh);
            read_num("low_carbon_kwh", out.energy.flow.has_low_carbon_kwh, out.energy.flow.low_carbon_kwh);
            read_num("cost_eur", out.energy.flow.has_cost_eur, out.energy.flow.cost_eur);
            read_num("gas_m3", out.energy.flow.has_gas_m3, out.energy.flow.gas_m3);
            read_num("water_m3", out.energy.flow.has_water_m3, out.energy.flow.water_m3);
        }
    }
    return true;
}

bool panel_parse_media_catalog(const char *body, PanelSnapshot &out) {
    const Json root = parse(body);
    if (!root) return false;
    text(out.media_catalog_source, value(root.get(), "source"));
    text(out.media_catalog_filter, value(root.get(), "filter"));
    text(out.media_catalog_country, value(root.get(), "country"));
    if (!out.media_catalog_country[0]) std::strcpy(out.media_catalog_country, "NL");
    text(out.media_catalog_query, value(root.get(), "query"));
    const cJSON *pg = cJSON_GetObjectItemCaseSensitive(root.get(), "page");
    const cJSON *tp = cJSON_GetObjectItemCaseSensitive(root.get(), "total_pages");
    const cJSON *ti = cJSON_GetObjectItemCaseSensitive(root.get(), "total_items");
    out.media_catalog_page = (cJSON_IsNumber(pg) && pg->valueint >= 1) ? static_cast<uint16_t>(pg->valueint) : 1;
    out.media_catalog_total_pages = (cJSON_IsNumber(tp) && tp->valueint >= 1) ? static_cast<uint16_t>(tp->valueint) : 1;
    out.media_catalog_total_items = (cJSON_IsNumber(ti) && ti->valueint >= 0) ? static_cast<uint16_t>(ti->valueint) : 0;
    out.media_catalog_ready = flag(root.get(), "ready");
    text(out.media_catalog_message, value(root.get(), "message"));
    out.media_catalog_count = 0;
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(root.get(), "items");
    if (cJSON_IsArray(items)) {
        const cJSON *node = nullptr;
        cJSON_ArrayForEach(node, items) {
            if (out.media_catalog_count == 24) break;
            if (!cJSON_IsObject(node)) continue;
            const char *id = value(node, "id");
            const char *name = value(node, "name");
            if (!id || !*id) continue;
            PanelMediaItem &it = out.media_catalog[out.media_catalog_count++];
            it = {};
            text(it.id, id);
            text(it.name, name && *name ? name : id);
            text(it.type, value(node, "type"));
            text(it.art, value(node, "art"));
            it.favorite = flag(node, "favorite");
        }
    }
    return true;
}
