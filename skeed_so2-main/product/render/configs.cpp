#include "configs.h"
#include "features/cheat/esp.h"
#include "render/menu.h"
#include "backend/imgui/imgui.h"
#include "getero/src/alice/ui/themes/themes.hpp"
#include "getero/src/core.hpp"
#include "getero/src/config/data_management.hpp"
#include "getero/src/alice/ui/widgets/widgets.hpp"
#include "getero/src/alice/ui/widgets/watermark/watermark.hpp"
#include "getero/src/alice/ui/widgets/keybinds/keybinds.hpp"
#include "getero/src/alice/ui/widgets/hit_logs/hit_logs.hpp"
#include "getero/src/alice/ui/binder/binder.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>
#include <shlobj.h>
#include <shellapi.h>
#pragma comment(lib, "advapi32.lib")
#include <sstream>
#include <fstream>
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cctype>
#include <cmath>
#include <vector>

#pragma comment(lib, "shell32.lib")

namespace configs
{
	static thread_local char g_err[256];

	const char* last_error()
	{
		return g_err;
	}

	static void set_err(const char* s)
	{
		snprintf(g_err, sizeof(g_err), "%s", s ? s : "");
	}

	std::wstring get_config_dir_w()
	{
		wchar_t path[MAX_PATH] = {};
		if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, path)))
			return L"";
		std::wstring dir(path);
		if (!dir.empty() && dir.back() != L'\\') dir += L'\\';
		dir += L"FloweringRecode";
		return dir;
	}

	std::string get_config_dir()
	{
		std::wstring w = get_config_dir_w();
		if (w.empty()) return {};
		int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
		if (n <= 0) return {};
		std::string s((size_t)n - 1, '\0');
		WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
		return s;
	}

	std::wstring get_killsound_dir_w()
	{
		std::wstring dir = get_config_dir_w();
		if (dir.empty()) return L"";
		if (dir.back() != L'\\' && dir.back() != L'/') dir += L'\\';
		dir += L"killsound";
		return dir;
	}

	bool ensure_directory()
	{
		std::wstring dir = get_config_dir_w();
		if (dir.empty()) { set_err("Documents path"); return false; }
		if (CreateDirectoryW(dir.c_str(), nullptr))
			return true;
		if (GetLastError() == ERROR_ALREADY_EXISTS) {
			const DWORD attributes = GetFileAttributesW(dir.c_str());
			if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY))
				return true;
		}
		set_err("CreateDirectory");
		return false;
	}

	std::string sanitize_config_name(const char* name)
	{
		if (!name) return {};
		std::string o;
		for (const char* p = name; *p; ++p) {
			unsigned char c = (unsigned char)*p;
			if (std::isalnum(c) || c == '_' || c == '-' || c == ' ')
				o += (char)c;
		}
		while (!o.empty() && o.front() == ' ') o.erase(o.begin());
		while (!o.empty() && o.back() == ' ') o.pop_back();
		for (char& c : o) if (c == ' ') c = '_';
		if (o.size() > 64) o.resize(64);
		return o;
	}

	static const uint8_t k_magic[8] = { 'F', 'R', 'C', 'F', 'G', 1, 0, 0 };

	static void xor_crypt(uint8_t* data, size_t len, const uint8_t salt[16])
	{
		static const uint8_t k_seed[] =
			"FloweringRecode_CfgKey_v1_\x7f\x91\xaa";
		for (size_t i = 0; i < len; ++i) {
			uint8_t k = (uint8_t)(k_seed[i % (sizeof(k_seed) - 1)] ^ salt[i % 16] ^ (uint8_t)(i * 1103515245u));
			data[i] ^= k;
		}
	}

	static void f4(std::ostringstream& o, const char* k, const float v[4])
	{
		char b[128];
		snprintf(b, sizeof(b), "%s=%.8g,%.8g,%.8g,%.8g\n", k, v[0], v[1], v[2], v[3]);
		o << b;
	}

	static void bf(std::ostringstream& o, const char* k, bool v) { o << k << '=' << (v ? 1 : 0) << '\n'; }
	static void sf(std::ostringstream& o, const char* k, float v)
	{
		char b[64]; snprintf(b, sizeof(b), "%s=%.8g\n", k, v); o << b;
	}
	static void intf(std::ostringstream& o, const char* k, int v) { o << k << '=' << v << '\n'; }

	static void clear_config_binds()
	{
		if (!getero::ctx)
			return;
		getero::Config& c = getero::ctx->config;
		c.espRectBinds.clear();
	}

	static void append_bind_lines(std::ostringstream& o)
	{
		if (!getero::ctx || !getero::ctx->alice)
			return;
		const getero::Config& c = getero::ctx->config;
		auto emit_group = [&](const char* group, const std::vector<alice::BindBool>& v) {
			for (const auto& b : v) {
				if (b.removed)
					continue;
				const int ti = (b.type == alice::BindType::Toggle) ? 0 : 1;
				const int vis = b.visible ? 1 : 0;
				char buf[192];
				snprintf(buf, sizeof(buf), "bb=%s|%d|%d|%d\n", group, ti, (int)b.key, vis);
				o << buf;
			}
		};
		emit_group("esp_rect", c.espRectBinds);
	}

	static void apply_bind_line(const std::string& val)
	{
		if (!getero::ctx || !getero::ctx->alice)
			return;
		const size_t p0 = val.find('|');
		const size_t p1 = val.find('|', p0 + 1);
		const size_t p2 = val.find('|', p1 + 1);
		if (p0 == std::string::npos || p1 == std::string::npos || p2 == std::string::npos)
			return;
		const std::string group = val.substr(0, p0);
		const int ti = atoi(val.substr(p0 + 1, p1 - p0 - 1).c_str());
		const int ki = atoi(val.substr(p1 + 1, p2 - p1 - 1).c_str());
		const int vis = atoi(val.substr(p2 + 1).c_str());

		alice::BindBool b{};
		b.type = (ti == 0) ? alice::BindType::Toggle : alice::BindType::Hold;
		b.key = (ImGuiKey)ki;
		b.visible = (vis != 0);
		b.listening = false;
		b.active = false;
		b.removed = false;
		b.ownsTarget = false;

		getero::Config& c = getero::ctx->config;
		if (group == "esp_rect") {
			b.target = &getero::c::get<bool>(c.espRect);
			b.name = "Rect";
			c.espRectBinds.push_back(b);
		}
	}

	static std::string build_plaintext()
	{
		std::ostringstream o;
		o << "v=2\n";
		bf(o, "esp_enabled", esp::g_esp_enabled);
		bf(o, "g_esp_box", esp::g_esp_box);
		bf(o, "g_esp_box_gradient_anim_left", esp::g_esp_box_gradient_anim_left);
		bf(o, "g_esp_box_gradient_anim_right", esp::g_esp_box_gradient_anim_right);
		bf(o, "g_esp_hp", esp::g_esp_hp);
		bf(o, "g_esp_name", esp::g_esp_name);
		bf(o, "g_esp_skeleton", esp::g_esp_skeleton);
		bf(o, "g_esp_hitbox_outline_fill", esp::g_esp_hitbox_outline_fill);
		bf(o, "g_esp_chams_gradient_anim_left", esp::g_esp_chams_gradient_anim_left);
		bf(o, "g_esp_chams_gradient_anim_right", esp::g_esp_chams_gradient_anim_right);
		bf(o, "g_esp_hitbox_glow", esp::g_esp_hitbox_glow);
		bf(o, "g_esp_glow_gradient_anim_left", esp::g_esp_glow_gradient_anim_left);
		bf(o, "g_esp_glow_gradient_anim_right", esp::g_esp_glow_gradient_anim_right);
		bf(o, "g_esp_weapon", esp::g_esp_weapon);
		bf(o, "g_esp_armor", esp::g_esp_armor);
		bf(o, "g_esp_avatar", esp::g_esp_avatar);
		bf(o, "g_esp_grenades", esp::g_esp_grenades);
		bf(o, "g_esp_grenade_show_timer", esp::g_esp_grenade_show_timer);
		bf(o, "g_esp_grenade_show_radius", esp::g_esp_grenade_show_radius);
		bf(o, "g_esp_grenade_particles", esp::g_esp_grenade_particles);
		bf(o, "g_esp_grenade_trails", esp::g_esp_grenade_trails);
		bf(o, "g_esp_grenade_trail_particles", esp::g_esp_grenade_trail_particles);
		sf(o, "g_esp_grenade_trail_length_sec", esp::g_esp_grenade_trail_length_sec);
		f4(o, "g_esp_grenade_trail_color", esp::g_esp_grenade_trail_color);
		f4(o, "g_esp_grenade_trail_color_grad", esp::g_esp_grenade_trail_color_grad);
		bf(o, "g_esp_hp_gradient", esp::g_esp_hp_gradient);
		bf(o, "g_esp_hp_show_text", esp::g_esp_hp_show_text);
		bf(o, "g_esp_hp_glow", esp::g_esp_hp_glow);
		bf(o, "g_esp_hp_glow_gradient", esp::g_esp_hp_glow_gradient);
		bf(o, "g_esp_armor_gradient", esp::g_esp_armor_gradient);
		bf(o, "g_esp_armor_show_text", esp::g_esp_armor_show_text);
		bf(o, "g_esp_armor_glow", esp::g_esp_armor_glow);
		bf(o, "g_esp_armor_glow_gradient", esp::g_esp_armor_glow_gradient);
		bf(o, "g_esp_corner_box", esp::g_esp_corner_box);
		bf(o, "g_esp_filled", esp::g_esp_filled);
		bf(o, "g_esp_snaplines_top", esp::g_esp_snaplines_top);
		bf(o, "g_esp_snaplines_bottom", esp::g_esp_snaplines_bottom);
		bf(o, "g_esp_circle", esp::g_esp_circle);
		bf(o, "g_esp_oof_arrows", esp::g_esp_oof_arrows);
		bf(o, "g_esp_money", esp::g_esp_money);
		bf(o, "g_esp_ping", esp::g_esp_ping);
		bf(o, "g_esp_name_gradient", esp::g_esp_name_gradient);
		bf(o, "g_esp_name_gradient_anim_left", esp::g_esp_name_gradient_anim_left);
		bf(o, "g_esp_name_gradient_anim_right", esp::g_esp_name_gradient_anim_right);
		bf(o, "g_esp_weapon_gradient_anim_left", esp::g_esp_weapon_gradient_anim_left);
		bf(o, "g_esp_weapon_gradient_anim_right", esp::g_esp_weapon_gradient_anim_right);
		bf(o, "g_esp_weapon_glow", esp::g_esp_weapon_glow);
		bf(o, "g_esp_weapon_glow_gradient", esp::g_esp_weapon_glow_gradient);
		bf(o, "g_esp_name_glow", esp::g_esp_name_glow);
		bf(o, "g_esp_name_glow_gradient", esp::g_esp_name_glow_gradient);
		bf(o, "g_esp_money_glow", esp::g_esp_money_glow);
		bf(o, "g_esp_money_glow_gradient", esp::g_esp_money_glow_gradient);
		bf(o, "g_esp_ping_glow", esp::g_esp_ping_glow);
		bf(o, "g_esp_ping_glow_gradient", esp::g_esp_ping_glow_gradient);
		bf(o, "g_esp_money_gradient", esp::g_esp_money_gradient);
		bf(o, "g_esp_money_gradient_anim_left", esp::g_esp_money_gradient_anim_left);
		bf(o, "g_esp_money_gradient_anim_right", esp::g_esp_money_gradient_anim_right);
		bf(o, "g_esp_ping_gradient", esp::g_esp_ping_gradient);
		bf(o, "g_esp_ping_gradient_anim_left", esp::g_esp_ping_gradient_anim_left);
		bf(o, "g_esp_ping_gradient_anim_right", esp::g_esp_ping_gradient_anim_right);
		bf(o, "g_esp_bullet_tracer", esp::g_esp_bullet_tracer);
		bf(o, "g_esp_hit_marker", esp::g_esp_hit_marker);
		bf(o, "g_esp_hit_sparks", esp::g_esp_hit_sparks);
		bf(o, "g_esp_kill_sound", esp::g_esp_kill_sound);
		sf(o, "g_esp_kill_sound_volume", esp::g_esp_kill_sound_volume);
		intf(o, "g_esp_kill_sound_index", esp::g_esp_kill_sound_index);
		sf(o, "g_esp_bullet_tracer_duration_sec", esp::g_esp_bullet_tracer_duration_sec);
		sf(o, "g_esp_hit_marker_duration_sec", esp::g_esp_hit_marker_duration_sec);
		sf(o, "g_esp_hit_sparks_duration_sec", esp::g_esp_hit_sparks_duration_sec);
		intf(o, "g_esp_hit_sparks_count", esp::g_esp_hit_sparks_count);
		sf(o, "g_esp_hit_sparks_spread", esp::g_esp_hit_sparks_spread);
		bf(o, "g_esp_armor_flag_gradient", esp::g_esp_armor_flag_gradient);
		bf(o, "g_esp_armor_flag_gradient_anim_left", esp::g_esp_armor_flag_gradient_anim_left);
		bf(o, "g_esp_armor_flag_gradient_anim_right", esp::g_esp_armor_flag_gradient_anim_right);
		bf(o, "g_esp_armor_flag_glow", esp::g_esp_armor_flag_glow);
		bf(o, "g_esp_armor_flag_glow_gradient", esp::g_esp_armor_flag_glow_gradient);
		bf(o, "g_esp_armor_flag_force", esp::g_esp_armor_flag_force);
		bf(o, "g_esp_device_enabled", esp::g_esp_device_enabled);
		bf(o, "g_esp_device_gradient_anim_left", esp::g_esp_device_gradient_anim_left);
		bf(o, "g_esp_device_gradient_anim_right", esp::g_esp_device_gradient_anim_right);
		bf(o, "g_esp_switching", esp::g_esp_switching);
		bf(o, "g_esp_switching_gradient", esp::g_esp_switching_gradient);
		bf(o, "g_esp_switching_gradient_anim_left", esp::g_esp_switching_gradient_anim_left);
		bf(o, "g_esp_switching_gradient_anim_right", esp::g_esp_switching_gradient_anim_right);
		bf(o, "g_kill_animated", esp::g_kill_animated);
		sf(o, "g_kill_fade_duration_sec", esp::g_kill_fade_duration_sec);
		bf(o, "g_soul_animation", esp::g_soul_animation);
		bf(o, "g_soul_gradient", esp::g_soul_gradient);
		bf(o, "g_soul_gradient_anim_left", esp::g_soul_gradient_anim_left);
		bf(o, "g_soul_gradient_anim_right", esp::g_soul_gradient_anim_right);
		sf(o, "g_soul_appear_delay_sec", esp::g_soul_appear_delay_sec);
		sf(o, "g_soul_lifetime_sec", esp::g_soul_lifetime_sec);
		bf(o, "g_esp_smooth_elements", esp::g_esp_smooth_elements);
		sf(o, "g_esp_smoke_radius_m", esp::g_esp_smoke_radius_m);
		sf(o, "g_esp_molotov_radius_m", esp::g_esp_molotov_radius_m);
		sf(o, "g_esp_glow_radius", esp::g_esp_glow_radius);
		bf(o, "Drawing_b_obs_bypass", Drawing::b_obs_bypass);
		f4(o, "accent", &alice::CThemes::current.colors.accent.x);
		f4(o, "g_esp_color_box", esp::g_esp_color_box);
		f4(o, "g_esp_color_box_grad", esp::g_esp_color_box_grad);
		f4(o, "g_esp_color_name", esp::g_esp_color_name);
		f4(o, "g_esp_color_hp_full", esp::g_esp_color_hp_full);
		f4(o, "g_esp_color_hp_low", esp::g_esp_color_hp_low);
		f4(o, "g_esp_color_armor", esp::g_esp_color_armor);
		f4(o, "g_esp_color_armor_low", esp::g_esp_color_armor_low);
		f4(o, "g_esp_color_weapon", esp::g_esp_color_weapon);
		f4(o, "g_esp_color_weapon_grad", esp::g_esp_color_weapon_grad);
		f4(o, "g_esp_color_skeleton", esp::g_esp_color_skeleton);
		f4(o, "g_esp_color_hitbox_fill", esp::g_esp_color_hitbox_fill);
		f4(o, "g_esp_color_hitbox_fill_bottom", esp::g_esp_color_hitbox_fill_bottom);
		f4(o, "g_esp_glow_color", esp::g_esp_glow_color);
		f4(o, "g_esp_glow_color_bottom", esp::g_esp_glow_color_bottom);
		f4(o, "g_esp_smoke_circle_outline_color", esp::g_esp_smoke_circle_outline_color);
		f4(o, "g_esp_molotov_circle_outline_color", esp::g_esp_molotov_circle_outline_color);
		f4(o, "g_esp_color_snaplines", esp::g_esp_color_snaplines);
		f4(o, "g_esp_color_circle", esp::g_esp_color_circle);
		f4(o, "g_esp_color_arrows", esp::g_esp_color_arrows);
		f4(o, "g_esp_color_money", esp::g_esp_color_money);
		f4(o, "g_esp_color_ping", esp::g_esp_color_ping);
		f4(o, "g_esp_color_money_grad", esp::g_esp_color_money_grad);
		f4(o, "g_esp_color_ping_grad", esp::g_esp_color_ping_grad);
		f4(o, "g_esp_color_device", esp::g_esp_color_device);
		f4(o, "g_esp_color_device_grad", esp::g_esp_color_device_grad);
		f4(o, "g_esp_color_switching", esp::g_esp_color_switching);
		f4(o, "g_esp_color_switching_grad", esp::g_esp_color_switching_grad);
		f4(o, "g_esp_color_name_grad", esp::g_esp_color_name_grad);
		f4(o, "g_esp_color_hit_marker", esp::g_esp_color_hit_marker);
		f4(o, "g_esp_color_hit_marker_grad", esp::g_esp_color_hit_marker_grad);
		f4(o, "g_esp_color_hit_sparks", esp::g_esp_color_hit_sparks);
		f4(o, "g_esp_color_hit_sparks_grad", esp::g_esp_color_hit_sparks_grad);
		f4(o, "g_soul_color_top", esp::g_soul_color_top);
		f4(o, "g_soul_color_bottom", esp::g_soul_color_bottom);
		f4(o, "g_esp_color_armor_flag", esp::g_esp_color_armor_flag);
		f4(o, "g_esp_color_armor_flag_grad", esp::g_esp_color_armor_flag_grad);
		f4(o, "g_esp_color_bullet_tracer", esp::g_esp_color_bullet_tracer);
		f4(o, "g_esp_grenade_icon_color", esp::g_esp_grenade_icon_color);
		f4(o, "g_esp_grenade_icon_color_grad", esp::g_esp_grenade_icon_color_grad);
		if (getero::ctx && getero::ctx->alice && getero::ctx->alice->widgets) {
			alice::CWidgets& w = *getero::ctx->alice->widgets;
			if (w.watermark)
				bf(o, "ui_widget_watermark", w.watermark->enabled);
			if (w.keybinds)
				bf(o, "ui_widget_keybinds", w.keybinds->enabled);
			if (w.hitLogs)
				bf(o, "ui_widget_hitlogs", w.hitLogs->enabled);
		}
		append_bind_lines(o);
		return o.str();
	}

	static bool parse_f4(const std::string& v, float out[4])
	{
		float a, b, c, d;
		int consumed = 0;
		if (sscanf_s(v.c_str(), "%f,%f,%f,%f %n", &a, &b, &c, &d, &consumed) != 4 ||
			static_cast<size_t>(consumed) != v.size() ||
			!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c) || !std::isfinite(d))
			return false;
		out[0] = a; out[1] = b; out[2] = c; out[3] = d;
		return true;
	}

	static void apply_line(const std::string& key, const std::string& val)
	{
		// Keep the main else-if chain under MSVC nesting limits.
		if (key == "g_esp_hit_marker")
		{
			esp::g_esp_hit_marker = (val == "1");
			return;
		}
		if (key == "g_esp_kill_sound") { esp::g_esp_kill_sound = (val == "1"); return; }
		if (key == "g_esp_kill_sound_volume") { esp::g_esp_kill_sound_volume = (float)atof(val.c_str()); return; }
		if (key == "g_esp_kill_sound_index") { esp::g_esp_kill_sound_index = atoi(val.c_str()); return; }
		if (key == "g_esp_bullet_tracer_duration_sec")
		{
			esp::g_esp_bullet_tracer_duration_sec = (float)atof(val.c_str());
			return;
		}
		if (key == "g_esp_hit_marker_duration_sec")
		{
			esp::g_esp_hit_marker_duration_sec = (float)atof(val.c_str());
			return;
		}
		if (key == "g_esp_hit_sparks")
		{
			esp::g_esp_hit_sparks = (val == "1");
			return;
		}
		if (key == "g_esp_hit_sparks_duration_sec")
		{
			esp::g_esp_hit_sparks_duration_sec = (float)atof(val.c_str());
			return;
		}
		if (key == "g_esp_hit_sparks_count")
		{
			esp::g_esp_hit_sparks_count = atoi(val.c_str());
			return;
		}
		if (key == "g_esp_hit_sparks_spread")
		{
			esp::g_esp_hit_sparks_spread = (float)atof(val.c_str());
			return;
		}
		if (key == "g_esp_color_hit_marker")
		{
			parse_f4(val, esp::g_esp_color_hit_marker);
			return;
		}
		if (key == "g_esp_color_hit_marker_grad")
		{
			parse_f4(val, esp::g_esp_color_hit_marker_grad);
			return;
		}
		if (key == "g_esp_color_hit_sparks")
		{
			parse_f4(val, esp::g_esp_color_hit_sparks);
			return;
		}
		if (key == "g_esp_color_hit_sparks_grad")
		{
			parse_f4(val, esp::g_esp_color_hit_sparks_grad);
			return;
		}
		if (key == "g_soul_color_top")
		{
			parse_f4(val, esp::g_soul_color_top);
			return;
		}
		if (key == "g_soul_color_bottom")
		{
			parse_f4(val, esp::g_soul_color_bottom);
			return;
		}
		if (key == "g_esp_bullet_tracer")
		{
			esp::g_esp_bullet_tracer = (val == "1");
			return;
		}

		// Flat if+return: MSVC C1061 on deep else-if chains in this function.
		if (key == "esp_enabled") { esp::g_esp_enabled = (val == "1"); return; }
		if (key == "g_esp_box") { esp::g_esp_box = (val == "1"); return; }
		if (key == "g_esp_box_gradient_anim_left") { esp::g_esp_box_gradient_anim_left = (val == "1"); return; }
		if (key == "g_esp_box_gradient_anim_right") { esp::g_esp_box_gradient_anim_right = (val == "1"); return; }
		if (key == "g_esp_box_gradient_animated") { esp::g_esp_box_gradient_anim_left = (val == "1"); esp::g_esp_box_gradient_anim_right = false; return; }
		if (key == "g_esp_hp") { esp::g_esp_hp = (val == "1"); return; }
		if (key == "g_esp_name") { esp::g_esp_name = (val == "1"); return; }
		if (key == "g_esp_skeleton") { esp::g_esp_skeleton = (val == "1"); return; }
		if (key == "g_esp_hitbox_outline_fill") { esp::g_esp_hitbox_outline_fill = (val == "1"); return; }
		if (key == "g_esp_chams_gradient_anim_left") { esp::g_esp_chams_gradient_anim_left = (val == "1"); return; }
		if (key == "g_esp_chams_gradient_anim_right") { esp::g_esp_chams_gradient_anim_right = (val == "1"); return; }
		if (key == "g_esp_chams_gradient_animated") { esp::g_esp_chams_gradient_anim_left = (val == "1"); esp::g_esp_chams_gradient_anim_right = false; return; }
		if (key == "g_esp_hitbox_glow") { esp::g_esp_hitbox_glow = (val == "1"); return; }
		if (key == "g_esp_glow_gradient_anim_left") { esp::g_esp_glow_gradient_anim_left = (val == "1"); return; }
		if (key == "g_esp_glow_gradient_anim_right") { esp::g_esp_glow_gradient_anim_right = (val == "1"); return; }
		if (key == "g_esp_glow_gradient_animated") { esp::g_esp_glow_gradient_anim_left = (val == "1"); esp::g_esp_glow_gradient_anim_right = false; return; }
		if (key == "g_esp_weapon") { esp::g_esp_weapon = (val == "1"); return; }
		if (key == "g_esp_armor") { esp::g_esp_armor = (val == "1"); return; }
		if (key == "g_esp_avatar") { esp::g_esp_avatar = (val == "1"); return; }
		if (key == "g_esp_grenades") { esp::g_esp_grenades = (val == "1"); return; }
		if (key == "g_esp_grenade_show_timer") { esp::g_esp_grenade_show_timer = (val == "1"); return; }
		if (key == "g_esp_grenade_show_radius") { esp::g_esp_grenade_show_radius = (val == "1"); return; }
		if (key == "g_esp_grenade_particles") { esp::g_esp_grenade_particles = (val == "1"); return; }
		if (key == "g_esp_grenade_trails") { esp::g_esp_grenade_trails = (val == "1"); return; }
		if (key == "g_esp_grenade_trail_particles") { esp::g_esp_grenade_trail_particles = (val == "1"); return; }
		if (key == "g_esp_grenade_trail_length_sec") { esp::g_esp_grenade_trail_length_sec = (float)atof(val.c_str()); return; }
		if (key == "g_esp_grenade_trail_color") { parse_f4(val, esp::g_esp_grenade_trail_color); return; }
		if (key == "g_esp_grenade_trail_color_grad") { parse_f4(val, esp::g_esp_grenade_trail_color_grad); return; }
		if (key == "g_esp_hp_gradient") { esp::g_esp_hp_gradient = (val == "1"); return; }
		if (key == "g_esp_hp_show_text") { esp::g_esp_hp_show_text = (val == "1"); return; }
		if (key == "g_esp_hp_glow") { esp::g_esp_hp_glow = (val == "1"); return; }
		if (key == "g_esp_hp_glow_gradient") { esp::g_esp_hp_glow_gradient = (val == "1"); return; }
		if (key == "g_esp_armor_gradient") { esp::g_esp_armor_gradient = (val == "1"); return; }
		if (key == "g_esp_armor_show_text") { esp::g_esp_armor_show_text = (val == "1"); return; }
		if (key == "g_esp_armor_glow") { esp::g_esp_armor_glow = (val == "1"); return; }
		if (key == "g_esp_armor_glow_gradient") { esp::g_esp_armor_glow_gradient = (val == "1"); return; }
		if (key == "g_esp_corner_box") { esp::g_esp_corner_box = (val == "1"); return; }
		if (key == "g_esp_filled") { esp::g_esp_filled = (val == "1"); return; }
		if (key == "g_esp_snaplines_top") { esp::g_esp_snaplines_top = (val == "1"); return; }
		if (key == "g_esp_snaplines_bottom") { esp::g_esp_snaplines_bottom = (val == "1"); return; }
		if (key == "g_esp_circle") { esp::g_esp_circle = (val == "1"); return; }
		if (key == "g_esp_oof_arrows") { esp::g_esp_oof_arrows = (val == "1"); return; }
		if (key == "g_esp_money") { esp::g_esp_money = (val == "1"); return; }
		if (key == "g_esp_ping") { esp::g_esp_ping = (val == "1"); return; }
		if (key == "g_esp_name_gradient") { esp::g_esp_name_gradient = (val == "1"); return; }
		if (key == "g_esp_name_gradient_anim_left") { esp::g_esp_name_gradient_anim_left = (val == "1"); return; }
		if (key == "g_esp_name_gradient_anim_right") { esp::g_esp_name_gradient_anim_right = (val == "1"); return; }
		if (key == "g_esp_name_gradient_animated") { esp::g_esp_name_gradient_anim_left = (val == "1"); esp::g_esp_name_gradient_anim_right = false; return; }
		if (key == "g_esp_weapon_gradient_anim_left") { esp::g_esp_weapon_gradient_anim_left = (val == "1"); return; }
		if (key == "g_esp_weapon_gradient_anim_right") { esp::g_esp_weapon_gradient_anim_right = (val == "1"); return; }
		if (key == "g_esp_weapon_gradient_animated") { esp::g_esp_weapon_gradient_anim_left = (val == "1"); esp::g_esp_weapon_gradient_anim_right = false; return; }
		if (key == "g_esp_weapon_glow") { esp::g_esp_weapon_glow = (val == "1"); return; }
		if (key == "g_esp_weapon_glow_gradient") { esp::g_esp_weapon_glow_gradient = (val == "1"); return; }
		if (key == "g_esp_name_glow") { esp::g_esp_name_glow = (val == "1"); return; }
		if (key == "g_esp_name_glow_gradient") { esp::g_esp_name_glow_gradient = (val == "1"); return; }
		if (key == "g_esp_money_glow") { esp::g_esp_money_glow = (val == "1"); return; }
		if (key == "g_esp_money_glow_gradient") { esp::g_esp_money_glow_gradient = (val == "1"); return; }
		if (key == "g_esp_ping_glow") { esp::g_esp_ping_glow = (val == "1"); return; }
		if (key == "g_esp_ping_glow_gradient") { esp::g_esp_ping_glow_gradient = (val == "1"); return; }
		if (key == "g_esp_money_gradient") { esp::g_esp_money_gradient = (val == "1"); return; }
		if (key == "g_esp_money_gradient_anim_left") { esp::g_esp_money_gradient_anim_left = (val == "1"); return; }
		if (key == "g_esp_money_gradient_anim_right") { esp::g_esp_money_gradient_anim_right = (val == "1"); return; }
		if (key == "g_esp_money_gradient_animated") { esp::g_esp_money_gradient_anim_left = (val == "1"); esp::g_esp_money_gradient_anim_right = false; return; }
		if (key == "g_esp_ping_gradient") { esp::g_esp_ping_gradient = (val == "1"); return; }
		if (key == "g_esp_ping_gradient_anim_left") { esp::g_esp_ping_gradient_anim_left = (val == "1"); return; }
		if (key == "g_esp_ping_gradient_anim_right") { esp::g_esp_ping_gradient_anim_right = (val == "1"); return; }
		if (key == "g_esp_ping_gradient_animated") { esp::g_esp_ping_gradient_anim_left = (val == "1"); esp::g_esp_ping_gradient_anim_right = false; return; }
		if (key == "g_esp_armor_flag_gradient") { esp::g_esp_armor_flag_gradient = (val == "1"); return; }
		if (key == "g_esp_armor_flag_gradient_anim_left") { esp::g_esp_armor_flag_gradient_anim_left = (val == "1"); return; }
		if (key == "g_esp_armor_flag_gradient_anim_right") { esp::g_esp_armor_flag_gradient_anim_right = (val == "1"); return; }
		if (key == "g_esp_armor_flag_gradient_animated") { esp::g_esp_armor_flag_gradient_anim_left = (val == "1"); esp::g_esp_armor_flag_gradient_anim_right = false; return; }
		if (key == "g_esp_armor_flag_glow") { esp::g_esp_armor_flag_glow = (val == "1"); return; }
		if (key == "g_esp_armor_flag_glow_gradient") { esp::g_esp_armor_flag_glow_gradient = (val == "1"); return; }
		if (key == "g_esp_armor_flag_force") { esp::g_esp_armor_flag_force = (val == "1"); return; }
		if (key == "g_esp_device_enabled") { esp::g_esp_device_enabled = (val == "1"); return; }
		if (key == "g_esp_device_gradient_anim_left") { esp::g_esp_device_gradient_anim_left = (val == "1"); return; }
		if (key == "g_esp_device_gradient_anim_right") { esp::g_esp_device_gradient_anim_right = (val == "1"); return; }
		if (key == "g_esp_switching") { esp::g_esp_switching = (val == "1"); return; }
		if (key == "g_esp_switching_gradient") { esp::g_esp_switching_gradient = (val == "1"); return; }
		if (key == "g_esp_switching_gradient_anim_left") { esp::g_esp_switching_gradient_anim_left = (val == "1"); return; }
		if (key == "g_esp_switching_gradient_anim_right") { esp::g_esp_switching_gradient_anim_right = (val == "1"); return; }
		if (key == "g_esp_switching_gradient_animated") { esp::g_esp_switching_gradient_anim_left = (val == "1"); esp::g_esp_switching_gradient_anim_right = false; return; }
		if (key == "g_kill_animated") { esp::g_kill_animated = (val == "1"); return; }
		if (key == "g_kill_fade_duration_sec") { esp::g_kill_fade_duration_sec = (float)atof(val.c_str()); return; }
		if (key == "g_soul_animation") { esp::g_soul_animation = (val == "1"); return; }
		if (key == "g_soul_gradient") { esp::g_soul_gradient = (val == "1"); return; }
		if (key == "g_soul_gradient_anim_left") { esp::g_soul_gradient_anim_left = (val == "1"); return; }
		if (key == "g_soul_gradient_anim_right") { esp::g_soul_gradient_anim_right = (val == "1"); return; }
		if (key == "g_soul_gradient_animated") { esp::g_soul_gradient_anim_left = (val == "1"); esp::g_soul_gradient_anim_right = false; return; }
		if (key == "g_soul_appear_delay_sec") { esp::g_soul_appear_delay_sec = (float)atof(val.c_str()); return; }
		if (key == "g_soul_lifetime_sec") { esp::g_soul_lifetime_sec = (float)atof(val.c_str()); return; }
		if (key == "g_esp_smooth_elements") { esp::g_esp_smooth_elements = (val == "1"); return; }
		if (key == "g_esp_smoke_radius_m") { esp::g_esp_smoke_radius_m = (float)atof(val.c_str()); return; }
		if (key == "g_esp_molotov_radius_m") { esp::g_esp_molotov_radius_m = (float)atof(val.c_str()); return; }
		if (key == "g_esp_glow_radius") { esp::g_esp_glow_radius = (float)atof(val.c_str()); return; }
		if (key == "Drawing_b_obs_bypass") { Drawing::b_obs_bypass = (val == "1"); return; }
		if (key == "accent") {
			float t[4];
			if (parse_f4(val, t))
				alice::CThemes::current.colors.accent = ImVec4(t[0], t[1], t[2], t[3]);
			return;
		}
		if (key == "g_esp_color_box") { parse_f4(val, esp::g_esp_color_box); return; }
		if (key == "g_esp_color_box_grad") { parse_f4(val, esp::g_esp_color_box_grad); return; }
		if (key == "g_esp_color_name") { parse_f4(val, esp::g_esp_color_name); return; }
		if (key == "g_esp_color_hp_full") { parse_f4(val, esp::g_esp_color_hp_full); return; }
		if (key == "g_esp_color_hp_low") { parse_f4(val, esp::g_esp_color_hp_low); return; }
		if (key == "g_esp_color_armor") { parse_f4(val, esp::g_esp_color_armor); return; }
		if (key == "g_esp_color_armor_low") { parse_f4(val, esp::g_esp_color_armor_low); return; }
		if (key == "g_esp_color_weapon") { parse_f4(val, esp::g_esp_color_weapon); return; }
		if (key == "g_esp_color_weapon_grad") { parse_f4(val, esp::g_esp_color_weapon_grad); return; }
		if (key == "g_esp_color_skeleton") { parse_f4(val, esp::g_esp_color_skeleton); return; }
		if (key == "g_esp_color_hitbox_fill") { parse_f4(val, esp::g_esp_color_hitbox_fill); return; }
		if (key == "g_esp_color_hitbox_fill_bottom") { parse_f4(val, esp::g_esp_color_hitbox_fill_bottom); return; }
		if (key == "g_esp_glow_color") { parse_f4(val, esp::g_esp_glow_color); return; }
		if (key == "g_esp_glow_color_bottom") { parse_f4(val, esp::g_esp_glow_color_bottom); return; }
		if (key == "g_esp_smoke_circle_outline_color") { parse_f4(val, esp::g_esp_smoke_circle_outline_color); return; }
		if (key == "g_esp_molotov_circle_outline_color") { parse_f4(val, esp::g_esp_molotov_circle_outline_color); return; }
		if (key == "g_esp_color_snaplines") { parse_f4(val, esp::g_esp_color_snaplines); return; }
		if (key == "g_esp_color_circle") { parse_f4(val, esp::g_esp_color_circle); return; }
		if (key == "g_esp_color_arrows") { parse_f4(val, esp::g_esp_color_arrows); return; }
		if (key == "g_esp_color_money") { parse_f4(val, esp::g_esp_color_money); return; }
		if (key == "g_esp_color_ping") { parse_f4(val, esp::g_esp_color_ping); return; }
		if (key == "g_esp_color_money_grad") { parse_f4(val, esp::g_esp_color_money_grad); return; }
		if (key == "g_esp_color_ping_grad") { parse_f4(val, esp::g_esp_color_ping_grad); return; }
		if (key == "g_esp_color_device") { parse_f4(val, esp::g_esp_color_device); return; }
		if (key == "g_esp_color_device_grad") { parse_f4(val, esp::g_esp_color_device_grad); return; }
		if (key == "g_esp_color_switching") { parse_f4(val, esp::g_esp_color_switching); return; }
		if (key == "g_esp_color_switching_grad") { parse_f4(val, esp::g_esp_color_switching_grad); return; }
		if (key == "g_esp_color_name_grad") { parse_f4(val, esp::g_esp_color_name_grad); return; }
		if (key == "g_esp_color_armor_flag") { parse_f4(val, esp::g_esp_color_armor_flag); return; }
		if (key == "g_esp_color_armor_flag_grad") { parse_f4(val, esp::g_esp_color_armor_flag_grad); return; }
		if (key == "g_esp_color_bullet_tracer") { parse_f4(val, esp::g_esp_color_bullet_tracer); return; }
		if (key == "g_esp_grenade_icon_color") { parse_f4(val, esp::g_esp_grenade_icon_color); return; }
		if (key == "g_esp_grenade_icon_color_grad") { parse_f4(val, esp::g_esp_grenade_icon_color_grad); return; }
		if (key == "ui_widget_watermark") {
			if (getero::ctx && getero::ctx->alice && getero::ctx->alice->widgets && getero::ctx->alice->widgets->watermark)
				getero::ctx->alice->widgets->watermark->enabled = (val == "1");
			return;
		}
		if (key == "ui_widget_keybinds") {
			if (getero::ctx && getero::ctx->alice && getero::ctx->alice->widgets && getero::ctx->alice->widgets->keybinds)
				getero::ctx->alice->widgets->keybinds->enabled = (val == "1");
			return;
		}
		if (key == "ui_widget_hitlogs") {
			if (getero::ctx && getero::ctx->alice && getero::ctx->alice->widgets && getero::ctx->alice->widgets->hitLogs)
				getero::ctx->alice->widgets->hitLogs->enabled = (val == "1");
			return;
		}
		if (key == "bb") {
			apply_bind_line(val);
			return;
		}
	}

	static constexpr uint32_t k_max_config_bytes = 10 * 1024 * 1024;
	static constexpr std::streamoff k_header_size = 8 + 16 + 4;

	static bool write_encrypted(const std::wstring& path, const std::string& plain, bool replace_existing)
	{
		if (plain.empty() || plain.size() > k_max_config_bytes) { set_err("size"); return false; }
		uint8_t salt[16] = {};
		HCRYPTPROV prov = 0;
		if (!CryptAcquireContextW(&prov, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
			for (int i = 0; i < 16; ++i) salt[i] = (uint8_t)(rand() ^ (i * 17));
		} else {
			const BOOL generated = CryptGenRandom(prov, 16, salt);
			CryptReleaseContext(prov, 0);
			if (!generated) { set_err("generate config salt"); return false; }
		}
		std::vector<uint8_t> buf(plain.begin(), plain.end());
		xor_crypt(buf.data(), buf.size(), salt);
		wchar_t temporary[MAX_PATH];
		const std::wstring dir = path.substr(0, path.find_last_of(L'\\'));
		if (!GetTempFileNameW(dir.c_str(), L"frc", 0, temporary)) {
			set_err("create temporary config");
			return false;
		}

		std::ofstream f(temporary, std::ios::binary);
		f.write((const char*)k_magic, 8);
		f.write((const char*)salt, 16);
		uint32_t sz = (uint32_t)buf.size();
		f.write((const char*)&sz, 4);
		f.write((const char*)buf.data(), buf.size());
		f.close();
		if (!f) {
			DeleteFileW(temporary);
			set_err("write config");
			return false;
		}

		const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace_existing ? MOVEFILE_REPLACE_EXISTING : 0);
		if (!MoveFileExW(temporary, path.c_str(), flags)) {
			const DWORD error = GetLastError();
			DeleteFileW(temporary);
			set_err(error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ? "exists" : "replace config");
			return false;
		}
		return true;
	}

	static bool read_decrypt(const std::wstring& path, std::string& out_plain)
	{
		std::ifstream f(path, std::ios::binary | std::ios::ate);
		if (!f) { set_err("open read"); return false; }
		const std::streamoff fsz = f.tellg();
		if (fsz < k_header_size) { set_err("short file"); return false; }
		f.seekg(0);
		char mg[8];
		uint8_t salt[16];
		uint32_t sz = 0;
		if (!f.read(mg, 8) || !f.read((char*)salt, 16) || !f.read((char*)&sz, 4)) {
			set_err("read config header");
			return false;
		}
		if (memcmp(mg, k_magic, 8) != 0) { set_err("bad magic"); return false; }
		if (sz == 0 || sz > k_max_config_bytes || fsz != k_header_size + sz) { set_err("size"); return false; }
		std::vector<uint8_t> buf(sz);
		if (!f.read((char*)buf.data(), sz)) { set_err("read config"); return false; }
		xor_crypt(buf.data(), buf.size(), salt);
		out_plain.assign((char*)buf.data(), buf.size());
		return true;
	}

	static std::wstring path_cfg(const std::string& name_no_ext)
	{
		std::wstring dir = get_config_dir_w();
		std::string safe = sanitize_config_name(name_no_ext.c_str());
		if (dir.empty() || safe.empty()) { set_err("config path"); return L""; }
		std::wstring n(safe.begin(), safe.end());
		return dir + L"\\" + n + L".cfg";
	}

	std::vector<std::string> list_configs()
	{
		std::vector<std::string> r;
		if (!ensure_directory()) return r;
		std::wstring dir = get_config_dir_w();
		std::wstring pat = dir + L"\\*.cfg";
		WIN32_FIND_DATAW fd;
		HANDLE h = FindFirstFileW(pat.c_str(), &fd);
		if (h == INVALID_HANDLE_VALUE) return r;
		do {
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
			std::wstring w = fd.cFileName;
			if (w.size() <= 4) continue;
			if (_wcsicmp(w.c_str() + w.size() - 4, L".cfg") != 0) continue;
			w.resize(w.size() - 4);
			char u[512];
			WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, u, sizeof(u), nullptr, nullptr);
			r.push_back(u);
		} while (FindNextFileW(h, &fd));
		FindClose(h);
		std::sort(r.begin(), r.end());
		return r;
	}

	bool create_config(const char* name_no_ext)
	{
		std::string s = sanitize_config_name(name_no_ext);
		if (s.empty()) { set_err("name"); return false; }
		if (!ensure_directory()) return false;
		std::wstring p = path_cfg(s);
		if (p.empty()) return false;
		if (!write_encrypted(p, build_plaintext(), false)) return false;
		set_err("ok");
		return true;
	}

	bool save_config(const char* name_no_ext)
	{
		std::string s = sanitize_config_name(name_no_ext);
		if (s.empty()) { set_err("name"); return false; }
		if (!ensure_directory()) return false;
		std::wstring p = path_cfg(s);
		if (p.empty() || !write_encrypted(p, build_plaintext(), true)) return false;
		set_err("ok");
		return true;
	}

	bool load_config(const char* name_no_ext)
	{
		std::string s = sanitize_config_name(name_no_ext);
		if (s.empty()) { set_err("name"); return false; }
		std::wstring p = path_cfg(s);
		if (p.empty()) return false;
		std::string plain;
		if (!read_decrypt(p, plain)) return false;
		clear_config_binds();
		std::istringstream iss(plain);
		std::string line;
		while (std::getline(iss, line)) {
			if (line.empty() || line.back() == '\r') {
				if (!line.empty() && line.back() == '\r') line.pop_back();
			}
			size_t eq = line.find('=');
			if (eq == std::string::npos) continue;
			std::string k = line.substr(0, eq);
			std::string v = line.substr(eq + 1);
			apply_line(k, v);
		}
		set_err("ok");
		return true;
	}

	bool delete_config(const char* name_no_ext)
	{
		std::string s = sanitize_config_name(name_no_ext);
		if (s.empty()) { set_err("name"); return false; }
		std::wstring p = path_cfg(s);
		if (p.empty()) return false;
		if (!DeleteFileW(p.c_str())) { set_err("delete"); return false; }
		set_err("ok");
		return true;
	}

	void open_config_directory()
	{
		if (!ensure_directory()) return;
		std::wstring dir = get_config_dir_w();
		ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	}
}
