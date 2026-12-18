#pragma once

#include "panel_service.h"

/** Normalize an HTTP or HTTPS origin (host + optional port, no path/query/userinfo). */
bool panel_normalize_origin(const char *url, char *out, size_t capacity);
/** Validate and normalize an 8-character pairing code (hyphens/spaces ignored, uppercased). */
bool panel_normalize_pairing_code(const char *code, char *out, size_t capacity);
/** Validate a bounded opaque token/identifier safe for JSON and HTTP headers. */
bool panel_valid_secret(const char *value, size_t minimum, size_t maximum);
/** Decode the pairing session and its bounded claimable profile list. */
bool panel_parse_profiles(const char *body, char *session, size_t capacity, PanelSnapshot &out);
/** Decode the per-display bearer token returned by a successful claim. */
bool panel_parse_token(const char *body, char *token, size_t capacity);
/** Decode the allowlisted dashboard payload into a PanelSnapshot. */
bool panel_parse_dashboard(const char *body, PanelSnapshot &out);
/** Decode a Radio Browser or Spotify media catalog payload into a PanelSnapshot. */
bool panel_parse_media_catalog(const char *body, PanelSnapshot &out);
/** Decode Home Assistant floors and rooms summaries into a PanelSnapshot. */
bool panel_parse_floors_rooms(const char *body, PanelSnapshot &out);
/** Decode Home-style controls for a selected HA Area into a PanelRoomView. */
bool panel_parse_room_detail(const char *body, PanelRoomView &out);
/** Decode security alarm panels (Ring/Tuya) and open sensors into a PanelSecurityState. */
bool panel_parse_security(const char *body, PanelSecurityState &out);
/** Decode the camera list payload into PanelSnapshot. */
bool panel_parse_cameras(const char *body, PanelSnapshot &out);
