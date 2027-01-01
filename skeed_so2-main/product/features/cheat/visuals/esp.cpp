#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "knife_skins.h"
#include <windows.h>
#include "esp.h"
#include "Offset.h"
#include "memory.h"
#include "console.h"
#include "imgui.h"
#include "backend/imgui/imgui_internal.h"
#include "clipper2/clipper.h"
#include "clipper2/clipper.triangulation.h"
#include "glow_shader.h"
#include "overlay.h"
#include "menu.h"
#include "kill_sound.h"
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cmath>
#include <cfloat>
#include <chrono>
#include <algorithm>
#include <vector>
#include <string>
#include <map>
#include <unordered_set>
#include <unordered_map>
#include <mutex>
#include <optional>
#include <atomic>
#include <thread>
#include <cctype>
#include <cstring>
#include <functional>

using namespace Clipper2Lib;

namespace esp
{
	static std::map<uint32_t, void*> s_avatar_cache;
	static std::vector<glow_vertex> s_glow_triangles;
	static std::vector<std::pair<std::vector<glow_vertex>, float>> s_kill_fade_glow_batches;
	static std::unordered_set<uint32_t> s_avatar_failed;
	static std::map<uint64_t, int> s_prev_health;
	static std::map<uint64_t, float> s_display_hp;
	static std::map<uint64_t, float> s_display_armor;
	static const float s_bar_anim_speed = 8.f; // скорость анимации баров при изменении HP/armor

	struct KillFadeSnapshot {
		PlayerData player;
		float anim_health = 1.f, anim_armor = 1.f;
	};
	static std::map<ImGuiID, KillFadeSnapshot> g_last_alive;
	struct KillFadeEntry { KillFadeSnapshot snap; double start_time_sec; };
	static std::vector<KillFadeEntry> g_kill_fade_entries;
	// Предыдущее здоровье по ID, чтобы отличать настоящий килл (переход HP > 0 -> HP <= 0)
	static std::map<ImGuiID, int> g_prev_hp;

	// --- Bullet tracer / step circles / OOF arrows / kill fade (external-style) ---
	struct BulletTracerEntry {
		float muzzle[3];
		float hit[3];
		double start_time_sec;
	};
	struct HitMarkerEntry {
		float hit[3];
		double start_time_sec;
	};
	struct HitSparkEntry {
		float origin[3];
		float vel[3];
		float life_sec;
		float thick;
		double start_time_sec;
		uint32_t seed;
	};
	static std::vector<BulletTracerEntry> g_bullet_tracers;
	static std::vector<HitMarkerEntry> g_hit_markers;
	static std::vector<HitSparkEntry> g_hit_sparks;

	// Отложенные выстрелы: регистрируем выстрел по игроку, а линию/KillAnimated рисуем когда он реально умер
	struct PendingShot {
		uint64_t player_base;
		float hit[3];
		float muzzle[3];
		double time_sec;
		// Снапшот для KillAnimated в момент выстрела
		KillFadeSnapshot snap;
	};
	static std::vector<PendingShot> g_pending_shots;
	static const double PENDING_SHOT_MAX_AGE_SEC = 1.0;

	struct StepCircleData { float pos[3]; double spawnTime; float alpha; };
	static std::vector<StepCircleData> g_stepCircles;
	struct PlayerCircleState { float last_pos[3]; double last_time; bool has_any; };
	static std::map<uintptr_t, PlayerCircleState> g_circleState;
	static std::map<ImGuiID, float> s_arrow_anim_map;
	struct SmoothElementsState {
		double first_seen_time = 0.0;
		bool initialized = false;
		std::string weapon_prev;
		std::string weapon_curr;
		float weapon_blend = 1.0f;
	};
	static std::map<ImGuiID, SmoothElementsState> g_smooth_elements_state;
	static const float SMOOTH_APPEAR_DURATION_SEC = 1.2f;
	static const float SMOOTH_WEAPON_SWAP_DURATION_SEC = 0.2f;

	struct WeaponSwitchAnim {
		double start_sec = 0.0;
		float duration_sec = 1.f;
	};
	static std::map<uint64_t, WeaponSwitchAnim> g_weapon_switch_anim;
	static std::map<uint64_t, std::string> g_switch_prev_weapon;

	static void matrix_inverse_4x4(const float* m, float* out)
	{
		float inv[16];
		inv[0] = m[5]*m[10]*m[15]-m[5]*m[11]*m[14]-m[9]*m[6]*m[15]+m[9]*m[7]*m[14]+m[13]*m[6]*m[11]-m[13]*m[7]*m[10];
		inv[4] = -m[4]*m[10]*m[15]+m[4]*m[11]*m[14]+m[8]*m[6]*m[15]-m[8]*m[7]*m[14]-m[12]*m[6]*m[11]+m[12]*m[7]*m[10];
		inv[8] = m[4]*m[9]*m[15]-m[4]*m[11]*m[13]-m[8]*m[5]*m[15]+m[8]*m[7]*m[13]+m[12]*m[5]*m[11]-m[12]*m[7]*m[9];
		inv[12] = -m[4]*m[9]*m[14]+m[4]*m[10]*m[13]+m[8]*m[5]*m[14]-m[8]*m[6]*m[13]-m[12]*m[5]*m[10]+m[12]*m[6]*m[9];
		inv[1] = -m[1]*m[10]*m[15]+m[1]*m[11]*m[14]+m[9]*m[2]*m[15]-m[9]*m[3]*m[14]-m[13]*m[2]*m[11]+m[13]*m[3]*m[10];
		inv[5] = m[0]*m[10]*m[15]-m[0]*m[11]*m[14]-m[8]*m[2]*m[15]+m[8]*m[3]*m[14]+m[12]*m[2]*m[11]-m[12]*m[3]*m[10];
		inv[9] = -m[0]*m[9]*m[15]+m[0]*m[11]*m[13]+m[8]*m[1]*m[15]-m[8]*m[3]*m[13]-m[12]*m[1]*m[11]+m[12]*m[3]*m[9];
		inv[13] = m[0]*m[9]*m[14]-m[0]*m[10]*m[13]-m[8]*m[1]*m[14]+m[8]*m[2]*m[13]+m[12]*m[1]*m[10]-m[12]*m[2]*m[9];
		inv[2] = m[1]*m[6]*m[15]-m[1]*m[7]*m[14]-m[5]*m[2]*m[15]+m[5]*m[3]*m[14]+m[13]*m[2]*m[7]-m[13]*m[3]*m[6];
		inv[6] = -m[0]*m[6]*m[15]+m[0]*m[7]*m[14]+m[4]*m[2]*m[15]-m[4]*m[3]*m[14]-m[12]*m[2]*m[7]+m[12]*m[3]*m[6];
		inv[10] = m[0]*m[5]*m[15]-m[0]*m[7]*m[13]-m[4]*m[1]*m[15]+m[4]*m[3]*m[13]+m[12]*m[1]*m[7]-m[12]*m[3]*m[5];
		inv[14] = -m[0]*m[5]*m[14]+m[0]*m[6]*m[13]+m[4]*m[1]*m[14]-m[4]*m[2]*m[13]-m[12]*m[1]*m[6]+m[12]*m[2]*m[5];
		inv[3] = -m[1]*m[6]*m[11]+m[1]*m[7]*m[10]+m[5]*m[2]*m[11]-m[5]*m[3]*m[10]-m[9]*m[2]*m[7]+m[9]*m[3]*m[6];
		inv[7] = m[0]*m[6]*m[11]-m[0]*m[7]*m[10]-m[4]*m[2]*m[11]+m[4]*m[3]*m[10]+m[8]*m[2]*m[7]-m[8]*m[3]*m[6];
		inv[11] = -m[0]*m[5]*m[11]+m[0]*m[7]*m[9]+m[4]*m[1]*m[11]-m[4]*m[3]*m[9]-m[8]*m[1]*m[7]+m[8]*m[3]*m[5];
		inv[15] = m[0]*m[5]*m[10]-m[0]*m[6]*m[9]-m[4]*m[1]*m[10]+m[4]*m[2]*m[9]+m[8]*m[1]*m[6]-m[8]*m[2]*m[5];
		float det = m[0]*inv[0]+m[1]*inv[4]+m[2]*inv[8]+m[3]*inv[12];
		if (std::fabs(det) < 1e-8f) { for (int i = 0; i < 16; i++) out[i] = m[i]; return; }
		det = 1.0f / det;
		for (int i = 0; i < 16; i++) out[i] = inv[i] * det;
	}
	static bool screen_to_world_pt(const float* m, float sw, float sh, float sx, float sy, float ndc_z, float* out3)
	{
		float inv[16];
		matrix_inverse_4x4(m, inv);
		float ndc_x = (sx / sw) * 2.f - 1.f;
		float ndc_y = 1.f - (sy / sh) * 2.f;
		float clip_x = ndc_x, clip_y = ndc_y, clip_z = ndc_z, clip_w = 1.f;
		float w = inv[3]*clip_x + inv[7]*clip_y + inv[11]*clip_z + inv[15]*clip_w;
		if (std::fabs(w) < 0.0001f) return false;
		float iw = 1.f / w;
		out3[0] = (inv[0]*clip_x+inv[4]*clip_y+inv[8]*clip_z+inv[12]*clip_w)*iw;
		out3[1] = (inv[1]*clip_x+inv[5]*clip_y+inv[9]*clip_z+inv[13]*clip_w)*iw;
		out3[2] = (inv[2]*clip_x+inv[6]*clip_y+inv[10]*clip_z+inv[14]*clip_w)*iw;
		return true;
	}
	static bool get_camera_muzzle(float* out_muzzle, float sw, float sh)
	{
		float cx = sw * 0.5f, cy = sh * 0.5f;
		float p_near[3], p_far[3];
		if (!screen_to_world_pt(g_view_matrix, sw, sh, cx, cy, 0.001f, p_near)) return false;
		if (!screen_to_world_pt(g_view_matrix, sw, sh, cx, cy, 0.5f, p_far)) return false;
		float dx = p_far[0]-p_near[0], dy = p_far[1]-p_near[1], dz = p_far[2]-p_near[2];
		float len = std::sqrt(dx*dx+dy*dy+dz*dz);
		if (len < 0.001f) return false;
		float fwd_x = dx/len, fwd_y = dy/len, fwd_z = dz/len;
		float right_x = fwd_z, right_y = 0.f, right_z = -fwd_x;
		float rlen = std::sqrt(right_x*right_x+right_y*right_y+right_z*right_z);
		if (rlen < 0.001f) return false;
		right_x /= rlen; right_y /= rlen; right_z /= rlen;

		// Чуть впереди камеры (не из головы) и максимально близко к визуальному дулу
		const float cam_forward = 0.12f;          // смещение вперёд вдоль взгляда
		const float muzzle_offset_right = 0.08f;  // немного левее, ближе к центру экрана
		const float muzzle_offset_up = -0.02f;    // ещё чуть ниже центра

		float cam_x = p_near[0] + fwd_x * cam_forward;
		float cam_y = p_near[1] + fwd_y * cam_forward;
		float cam_z = p_near[2] + fwd_z * cam_forward;

		out_muzzle[0] = cam_x + right_x * muzzle_offset_right;
		out_muzzle[1] = cam_y + right_y * muzzle_offset_right + muzzle_offset_up;
		out_muzzle[2] = cam_z + right_z * muzzle_offset_right;
		return true;
	}
	static float get_clip_w(const float* mat, float x, float y, float z)
	{
		return mat[3]*x + mat[7]*y + mat[11]*z + mat[15];
	}
	static void world_to_screen_from_matrix(const float* m, float x, float y, float z, float sw, float sh, ImVec2* out_screen)
	{
		float w = m[3]*x + m[7]*y + m[11]*z + m[15];
		float px = m[0]*x + m[4]*y + m[8]*z + m[12];
		float py = m[1]*x + m[5]*y + m[9]*z + m[13];
		if (w < 0.001f) { px *= -1.f; py *= -1.f; w = -w; }
		float ndc_x = px / w, ndc_y = py / w;
		out_screen->x = (ndc_x + 1.f) * 0.5f * sw;
		out_screen->y = (1.f - ndc_y) * 0.5f * sh;
	}
	static void DrawDirectionArrow(ImDrawList* draw, const ImVec2& screenCenter, const ImVec2& targetPos, float alpha, ImU32 overrideColor)
	{
		if (alpha <= 0.f) return;
		ImVec2 dir(targetPos.x - screenCenter.x, targetPos.y - screenCenter.y);
		float len = std::sqrt(dir.x*dir.x+dir.y*dir.y);
		if (len < 1.f) return;
		dir.x /= len; dir.y /= len;
		float r = 200.f, size = 20.f;
		ImVec2 perp(-dir.y, dir.x);
		ImVec2 baseCenter(screenCenter.x + dir.x * r, screenCenter.y + dir.y * r);
		float backShift = size * 0.30f, halfWidth = size * 0.54f;
		ImVec2 backCenter(baseCenter.x - dir.x * backShift, baseCenter.y - dir.y * backShift);
		ImVec2 tip(backCenter.x + dir.x * size, backCenter.y + dir.y * size);
		ImVec2 p1(backCenter.x + perp.x * halfWidth, backCenter.y + perp.y * halfWidth);
		ImVec2 p2(backCenter.x - perp.x * halfWidth, backCenter.y - perp.y * halfWidth);
		float stroke = (std::max)(1.05f, (std::min)(size * 0.075f, 2.25f));
		ImVec4 baseUser = ImGui::ColorConvertU32ToFloat4(overrideColor);
		baseUser.w *= alpha;
		ImVec4 glow4 = baseUser;
		glow4.w = (std::max)(0.f, (std::min)(alpha * 0.14f, 1.f));
		ImU32 baseCol = ImGui::ColorConvertFloat4ToU32(baseUser);
		auto MulA = [](ImVec4 c, float m) { c.w = (std::max)(0.f, (std::min)(c.w * m, 1.f)); return c; };
		auto ScaleFrom = [](const ImVec2& p, const ImVec2& center, float s) {
			return ImVec2(center.x + (p.x - center.x) * s, center.y + (p.y - center.y) * s);
		};
		ImVec2 c((tip.x+p1.x+p2.x)/3.f, (tip.y+p1.y+p2.y)/3.f);
		if (alpha > 0.06f) {
			ImVec2 sh(1.f, 1.f);
			ImU32 shCol = ImGui::ColorConvertFloat4ToU32(ImVec4(0,0,0,0.18f*alpha));
			draw->AddTriangle(ImVec2(tip.x+sh.x,tip.y+sh.y), ImVec2(p1.x+sh.x,p1.y+sh.y), ImVec2(p2.x+sh.x,p2.y+sh.y), shCol, stroke + 1.2f);
		}
		if (alpha > 0.06f) {
			ImU32 gOuter = ImGui::ColorConvertFloat4ToU32(MulA(glow4, 0.40f));
			ImU32 gInner = ImGui::ColorConvertFloat4ToU32(MulA(glow4, 0.75f));
			draw->AddTriangleFilled(ScaleFrom(tip,c,1.22f), ScaleFrom(p1,c,1.22f), ScaleFrom(p2,c,1.22f), gOuter);
			draw->AddTriangleFilled(ScaleFrom(tip,c,1.12f), ScaleFrom(p1,c,1.12f), ScaleFrom(p2,c,1.12f), gInner);
		}
		draw->AddTriangle(tip, p1, p2, baseCol, stroke);
		if (alpha > 0.12f) {
			ImU32 hi = ImGui::ColorConvertFloat4ToU32(ImVec4(1,1,1,0.07f*alpha));
			draw->AddLine(p1, tip, hi, (std::max)(0.8f, (std::min)(stroke*0.45f, 1.2f)));
		}
	}
	static void DrawGroundCircleGradient(ImDrawList* draw_list, const float* mat, float sw, float sh, const float* pos3, float alpha)
	{
		if (alpha <= 0.f) return;
		const int segments = 64;
		float center3D[3] = { pos3[0], pos3[1] - 0.1f, pos3[2] };
		float radiusWorld = 0.35f;
		ImU32 colTop = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_circle[0], g_esp_color_circle[1], g_esp_color_circle[2], g_esp_color_circle[3]));
		ImU32 colBot = colTop;
		auto lerp_c = [](ImU32 a, ImU32 b, float t) {
			t = (t < 0.f) ? 0.f : (t > 1.f) ? 1.f : t;
			int r1 = (a >> 0) & 0xFF, g1 = (a >> 8) & 0xFF, b1 = (a >> 16) & 0xFF, a1 = (a >> 24) & 0xFF;
			int r2 = (b >> 0) & 0xFF, g2 = (b >> 8) & 0xFF, b2 = (b >> 16) & 0xFF, a2 = (b >> 24) & 0xFF;
			return IM_COL32((int)(r1+(r2-r1)*t),(int)(g1+(g2-g1)*t),(int)(b1+(b2-b1)*t),(int)(a1+(a2-a1)*t));
		};
		if (alpha > 0.3f) {
			for (int glow = 1; glow <= 2; glow++) {
				float glowRadius = radiusWorld * (1.f + glow * 0.04f);
				float glowAlpha = alpha * (0.15f / glow);
				float prev[2]; bool hasPrev = false;
				for (int i = 0; i <= segments; ++i) {
					float ang = (2.f * 3.14159265f * i) / segments;
					float t = (std::cos(ang) + 1.f) * 0.5f;
					ImU32 col = lerp_c(colBot, colTop, t);
					int ga = (int)(glowAlpha * 255); if (ga > 255) ga = 255;
					ImU32 glowCol = (col & 0x00FFFFFF) | (ga << 24);
					float p3[3] = { center3D[0]+std::cos(ang)*glowRadius, center3D[1], center3D[2]+std::sin(ang)*glowRadius };
					float s[2];
					if (!world_to_screen(p3, s, mat, sw, sh)) continue;
					if (!hasPrev) { prev[0]=s[0]; prev[1]=s[1]; hasPrev=true; continue; }
					draw_list->AddLine(ImVec2(prev[0],prev[1]), ImVec2(s[0],s[1]), glowCol, 1.f);
					prev[0]=s[0]; prev[1]=s[1];
				}
			}
		}
		float prev2[2]; bool hasP = false;
		for (int i = 0; i <= segments; ++i) {
			float ang = (2.f * 3.14159265f * i) / segments;
			float t = (std::cos(ang) + 1.f) * 0.5f;
			ImU32 col = lerp_c(colBot, colTop, t);
			int fa = (int)(alpha * 255); if (fa > 255) fa = 255;
			ImU32 finalCol = (col & 0x00FFFFFF) | (fa << 24);
			float p3[3] = { center3D[0]+std::cos(ang)*radiusWorld, center3D[1], center3D[2]+std::sin(ang)*radiusWorld };
			float p2[2];
			if (!world_to_screen(p3, p2, mat, sw, sh)) continue;
			if (!hasP) { prev2[0]=p2[0]; prev2[1]=p2[1]; hasP=true; continue; }
			float thickness = 1.5f * alpha;
			draw_list->AddLine(ImVec2(prev2[0],prev2[1]), ImVec2(p2[0],p2[1]), finalCol, thickness);
			prev2[0]=p2[0]; prev2[1]=p2[1];
		}
	}

	void register_shot_for_tracer(float hit_x, float hit_y, float hit_z, uint64_t target_base)
	{
		// Даже если трейсер выключен, сохраняем выстрел:
		// он нужен для Bullet Tracer на подтверждённом килле.
		if (!g_matrix_valid) return;

		float muzzle[3];
		float sw = ImGui::GetIO().DisplaySize.x, sh = ImGui::GetIO().DisplaySize.y;
		if (!get_camera_muzzle(muzzle, sw, sh)) return;

		// Как в external: сохраняем "ожидающий" выстрел, а саму линию покажем только при килле
		PendingShot ps{};
		ps.player_base = target_base;
		ps.hit[0] = hit_x;
		ps.hit[1] = hit_y;
		ps.hit[2] = hit_z;
		ps.muzzle[0] = muzzle[0];
		ps.muzzle[1] = muzzle[1];
		ps.muzzle[2] = muzzle[2];
		ps.time_sec = ImGui::GetTime();

		// Сохраняем снапшот в момент выстрела для совместимости/фолбэка трейсера.
		for (const auto& p : g_players) {
			if (p.base == target_base) {
				ps.snap.player = p;
				int hp = (p.health < 0) ? 0 : (p.health > 100) ? 100 : p.health;
				int arm = (p.armor < 0) ? 0 : (p.armor > 100) ? 100 : p.armor;
				ps.snap.anim_health = (hp > 100) ? 1.f : (hp < 0) ? 0.f : hp / 100.f;
				ps.snap.anim_armor = (arm > 100) ? 1.f : (arm < 0) ? 0.f : arm / 100.f;
				break;
			}
		}

		// Для каждого игрока храним только последний шот (за последние 1 c),
		// чтобы KillAnimated и BulletTracer всегда использовали именно пулю, которая его добила.
		for (auto it = g_pending_shots.begin(); it != g_pending_shots.end(); ) {
			if (it->player_base == target_base) it = g_pending_shots.erase(it);
			else ++it;
		}

		g_pending_shots.push_back(ps);
	}

	static void utf16_to_utf8(uint16_t c, std::string& out)
	{
		if (c < 0x80)
			out += (char)c;
		else if (c < 0x800)
		{
			out += (char)(0xC0 | (c >> 6));
			out += (char)(0x80 | (c & 0x3F));
		}
		else if (c < 0xD800 || c > 0xDFFF)
		{
			out += (char)(0xE0 | (c >> 12));
			out += (char)(0x80 | ((c >> 6) & 0x3F));
			out += (char)(0x80 | (c & 0x3F));
		}
	}

	static bool read_unity_string(mem::Memory* mem, uint64_t string_ptr, std::string& out)
	{
		if (!string_ptr || !mem) return false;
		int32_t length = 0;
		if (!mem->Read(string_ptr + 0x10, &length, sizeof(length))) return false;
		if (length <= 0 || length > 64) return false;
		std::vector<char16_t> buf((size_t)length);
		if (!mem->Read(string_ptr + 0x14, buf.data(), (size_t)length * sizeof(char16_t))) return false;
		out.clear();
		for (int i = 0; i < length; i++)
			utf16_to_utf8(buf[i], out);
		return true;
	}

	static const char* get_weapon_icon_by_id(int id)
	{
		switch (id) {
		case 11: return "D";
		case 12: return "G";
		case 13: return "E";
		case 15: return "A";
		case 16: return "H";
		case 17: return "C";
		case 18: return "B";
		case 32: return "L";
		case 33: return "I";
		case 34: return "N";
		case 35: return "P";
		case 36: return "M";
		case 37: return "K";
		case 42: return "Q";
		case 43: return "T";
		case 44: return "W";
		case 45: return "V";
		case 46: return "S";
		case 47: return "U";
		case 48: return "R";
		case 49: return "Q";
		case 51: return "Z";
		case 52: return "a";
		case 53: return "X";
		case 54: return "a";
		case 62: return "b";
		case 63: return "c";
		case 64: return "g";
		case 65: return "e";
		case 70: return "[";
		case 71: return "1";
		case 72: return "4";
		case 73: return "7";
		case 75: return "8";
		case 77: return "2";
		case 78: return "3";
		case 79: return "0";
		case 80: return "7";
		case 81: return "9";
		case 82: return "6";
		case 83: return "]";
		case 85: return "4";
		case 86: return "4";
		case 88: return "7";
		case 91: return "j";
		case 92: return "k";
		case 93: return "i";
		case 94: return "n";
		case 95: return "n";
		case 100: return "o";
		default: return nullptr;
		}
	}

	// Смок: id 92 (иконка "k") — по логу; плюс id 70 с иконкой "["
	static bool is_smoke_grenade(int id)
	{
		if (id == 92) return true;
		const char* icon = get_weapon_icon_by_id(id);
		return icon && std::strcmp(icon, "[") == 0;
	}
	// Молотов / термит: id 94, 95
	static bool is_molotov_grenade(int id) { return id == 94 || id == 95; }

	static const char* get_weapon_icon_by_name(const char* weapon_name)
	{
		if (!weapon_name || weapon_name[0] == '\0') return nullptr;
		std::string name(weapon_name);
		std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		if (name.find("g22") != std::string::npos) return get_weapon_icon_by_id(11);
		if (name.find("usp") != std::string::npos) return get_weapon_icon_by_id(12);
		if (name.find("p350") != std::string::npos) return get_weapon_icon_by_id(13);
		if (name.find("desert") != std::string::npos || name.find("eagle") != std::string::npos || name.find("deagle") != std::string::npos) return get_weapon_icon_by_id(15);
		if (name.find("tec") != std::string::npos) return get_weapon_icon_by_id(16);
		if (name.find("f/s") != std::string::npos || name.find("fs") != std::string::npos) return get_weapon_icon_by_id(17);
		if (name.find("beretta") != std::string::npos) return get_weapon_icon_by_id(18);
		if (name.find("ump") != std::string::npos) return get_weapon_icon_by_id(32);
		if (name.find("akimbo") != std::string::npos && name.find("uzi") != std::string::npos) return get_weapon_icon_by_id(33);
		if (name.find("mp7") != std::string::npos) return get_weapon_icon_by_id(34);
		if (name.find("p90") != std::string::npos) return get_weapon_icon_by_id(35);
		if (name.find("mp5") != std::string::npos) return get_weapon_icon_by_id(36);
		if (name.find("mac10") != std::string::npos || name.find("mac-10") != std::string::npos) return get_weapon_icon_by_id(37);
		if (name.find("val") != std::string::npos) return get_weapon_icon_by_id(42);
		if (name.find("m4a1") != std::string::npos) return get_weapon_icon_by_id(43);
		if (name.find("akr") != std::string::npos && name.find("12") == std::string::npos) return get_weapon_icon_by_id(44);
		if (name.find("akr12") != std::string::npos || (name.find("akr") != std::string::npos && name.find("12") != std::string::npos)) return get_weapon_icon_by_id(45);
		if (name.find("m40") != std::string::npos) return get_weapon_icon_by_id(52);
		if (name.find("m110") != std::string::npos) return get_weapon_icon_by_id(53);
		if (name.find("m4") != std::string::npos || name == "m4") return get_weapon_icon_by_id(46);
		if (name.find("m16") != std::string::npos) return get_weapon_icon_by_id(47);
		if (name.find("famas") != std::string::npos) return get_weapon_icon_by_id(48);
		if (name.find("fn fal") != std::string::npos || name.find("fal") != std::string::npos) return get_weapon_icon_by_id(49);
		if (name.find("awm") != std::string::npos) return get_weapon_icon_by_id(51);
		if (name.find("mallard") != std::string::npos) return get_weapon_icon_by_id(54);
		if (name.find("sm1014") != std::string::npos || name.find("m1014") != std::string::npos) return get_weapon_icon_by_id(62);
		if (name.find("fabm") != std::string::npos) return get_weapon_icon_by_id(63);
		if (name.find("m60") != std::string::npos) return get_weapon_icon_by_id(64);
		if (name.find("spas") != std::string::npos) return get_weapon_icon_by_id(65);
		if (name.find("knife") != std::string::npos && name.find("bayonet") == std::string::npos &&
			name.find("karambit") == std::string::npos && name.find("butterfly") == std::string::npos &&
			name.find("flip") == std::string::npos && name.find("kunai") == std::string::npos &&
			name.find("scorpion") == std::string::npos && name.find("tanto") == std::string::npos &&
			name.find("dual") == std::string::npos && name.find("kukri") == std::string::npos &&
			name.find("stiletto") == std::string::npos && name.find("mantis") == std::string::npos &&
			name.find("fang") == std::string::npos && name.find("sting") == std::string::npos) return get_weapon_icon_by_id(70);
		if (name.find("bayonet") != std::string::npos) return get_weapon_icon_by_id(71);
		if (name.find("karambit") != std::string::npos) return get_weapon_icon_by_id(72);
		if (name.find("kommando") != std::string::npos) return get_weapon_icon_by_id(73);
		if (name.find("butterfly") != std::string::npos) return get_weapon_icon_by_id(75);
		if (name.find("flip") != std::string::npos) return get_weapon_icon_by_id(77);
		if (name.find("kunai") != std::string::npos) return get_weapon_icon_by_id(78);
		if (name.find("scorpion") != std::string::npos) return get_weapon_icon_by_id(79);
		if (name.find("tanto") != std::string::npos) return get_weapon_icon_by_id(80);
		if (name.find("dual") != std::string::npos && name.find("dagger") != std::string::npos) return get_weapon_icon_by_id(81);
		if (name.find("kukri") != std::string::npos) return get_weapon_icon_by_id(82);
		if (name.find("stiletto") != std::string::npos) return get_weapon_icon_by_id(83);
		if (name.find("mantis") != std::string::npos) return get_weapon_icon_by_id(85);
		if (name.find("fang") != std::string::npos) return get_weapon_icon_by_id(86);
		if (name.find("sting") != std::string::npos) return get_weapon_icon_by_id(88);
		if (name.find("he") != std::string::npos || name.find("grenade") != std::string::npos) {
			if (name.find("smoke") == std::string::npos && name.find("flash") == std::string::npos &&
				name.find("molotov") == std::string::npos && name.find("thermite") == std::string::npos &&
				name.find("incendiary") == std::string::npos) return get_weapon_icon_by_id(91);
		}
		if (name.find("smoke") != std::string::npos) return get_weapon_icon_by_id(92);
		if (name.find("flash") != std::string::npos) return get_weapon_icon_by_id(93);
		if (name.find("molotov") != std::string::npos) return get_weapon_icon_by_id(94);
		if (name.find("thermite") != std::string::npos || name.find("incendiary") != std::string::npos) return get_weapon_icon_by_id(95);
		if (name.find("bomb") != std::string::npos || name.find("c4") != std::string::npos) return get_weapon_icon_by_id(100);
		return nullptr;
	}

	// Длительность локаута стрельбы при свапе на это оружие (сек): Deagle 0.65, пистолеты 0.80, остальное 1.0
	static float weapon_switch_duration_sec_from_name(const std::string& weapon_name)
	{
		if (weapon_name.empty()) return 1.f;
		std::string name = weapon_name;
		std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		if (name.find("desert") != std::string::npos || name.find("deagle") != std::string::npos || name.find("eagle") != std::string::npos)
			return 0.65f;
		if (name.find("g22") != std::string::npos) return 0.80f;
		if (name.find("usp") != std::string::npos) return 0.80f;
		if (name.find("p350") != std::string::npos) return 0.80f;
		if (name.find("tec") != std::string::npos) return 0.80f;
		if (name.find("f/s") != std::string::npos) return 0.80f;
		if (name.find("beretta") != std::string::npos) return 0.80f;
		if (name.find("p250") != std::string::npos) return 0.80f;
		if (name.find("five") != std::string::npos && name.find("seven") != std::string::npos) return 0.80f;
		return 1.0f;
	}

	static float switching_display_alpha(uint64_t player_base, double now_sec)
	{
		if (!g_esp_switching) return 0.f;
		auto it = g_weapon_switch_anim.find(player_base);
		if (it == g_weapon_switch_anim.end()) return 0.f;
		float d = it->second.duration_sec;
		double t0 = it->second.start_sec;
		float e = (float)(now_sec - t0);
		if (e >= d) {
			g_weapon_switch_anim.erase(it);
			return 0.f;
		}
		float fi = (std::min)(0.12f, d * 0.35f);
		float fo = fi;
		float a = 1.f;
		if (e < fi) a = e / fi;
		else if (e > d - fo) a = (d - e) / fo;
		if (a < 0.f) a = 0.f;
		if (a > 1.f) a = 1.f;
		return a;
	}

	uint64_t g_client_world    = 0;
	uint64_t g_local_player    = 0;
	uint8_t  g_local_actor_id  = 0;
	uint8_t  g_local_team      = 0;

	// Cached klass pointers (resolved once per find_client_world)
	static uint64_t s_world_klass        = 0;
	static uint64_t s_player_klass       = 0;
	static uint64_t s_grenade_klass      = 0;
	static uint64_t s_grenade_col_klass  = 0;
	static uint64_t s_player_model_klass = 0;
	static uint64_t s_weapon_part_klass  = 0;
	static uint64_t s_camera_comp_klass  = 0;
	float g_view_matrix[16] = { 0 };
	bool g_matrix_valid = false;
	std::vector<PlayerData> g_players;
	std::vector<GrenadeData> g_grenades;
	std::vector<DeployedSmokeData> g_deployed_smokes;
	std::vector<DeployedMolotovData> g_deployed_molotovs;
	bool g_esp_enabled = true;
	bool g_esp_box = true;
	bool g_esp_hp = false;
	bool g_esp_name = false;
	bool g_esp_skeleton = false;
	float g_esp_color_skeleton[4] = { 1.f, 1.f, 1.f, 1.f };
	static const float g_skeleton_thickness = 1.5f;
	bool g_esp_weapon = false;
	bool g_esp_weapon_icon = true;
	bool g_esp_weapon_text = true;
	bool g_esp_armor = false;
	bool g_esp_avatar = false;
	bool g_esp_grenades = false;
	bool g_esp_grenade_show_timer = true;
	bool g_esp_grenade_show_radius = true;
	bool g_esp_grenade_particles = false;
	bool g_esp_grenade_trails = false;
	bool g_esp_grenade_trail_particles = true;
	float g_esp_grenade_trail_length_sec = 0.32f;
	float g_esp_grenade_trail_color[4] = { 0.92f, 0.95f, 1.f, 1.f };
	float g_esp_grenade_trail_color_grad[4] = { 0.28f, 0.72f, 1.f, 1.f };
	float g_esp_smoke_radius_m = 3.f;
	float g_esp_smoke_circle_outline_color[4] = { 0.5f, 0.25f, 0.95f, 1.f };
	float g_esp_molotov_circle_outline_color[4] = { 0.95f, 0.4f, 0.1f, 1.f };
	float g_esp_grenade_icon_color[4] = { 1.f, 1.f, 1.f, 1.f };
	float g_esp_grenade_icon_color_grad[4] = { 0.45f, 0.9f, 1.f, 1.f };
	float g_esp_molotov_radius_m = 2.5f;
	float g_esp_color_box[4] = { 1.f, 1.f, 1.f, 1.f };
	float g_esp_color_box_grad[4] = { 1.f, 1.f, 1.f, 1.f };
	bool g_esp_box_gradient_anim_left = false;
	bool g_esp_box_gradient_anim_right = false;
	float g_esp_color_name[4] = { 1.f, 1.f, 1.f, 1.f };
	float g_esp_color_hp_full[4] = { 0.69f, 1.f, 0.31f, 1.f };
	float g_esp_color_hp_low[4] = { 1.f, 0.2f, 0.31f, 1.f };
	float g_esp_color_armor[4] = { 0.4f, 0.55f, 0.9f, 1.f };
	float g_esp_color_armor_low[4] = { 0.2f, 0.35f, 0.7f, 1.f };
	float g_esp_color_weapon[4] = { 1.f, 1.f, 1.f, 1.f };
	float g_esp_color_weapon_grad[4] = { 1.f, 1.f, 1.f, 1.f };

	// Gradient / текст / glow для баров HP и Armor
	bool g_esp_hp_gradient = true;
	bool g_esp_hp_show_text = true;
	bool g_esp_hp_glow = true;
	bool g_esp_hp_glow_gradient = false;
	bool g_esp_armor_gradient = true;
	bool g_esp_armor_show_text = false;
	bool g_esp_armor_glow = true;
	bool g_esp_armor_glow_gradient = false;

	bool g_esp_corner_box = false;
	bool g_esp_filled = false;
	bool g_esp_snaplines_top = false;
	bool g_esp_snaplines_bottom = false;
	bool g_esp_circle = false;
	bool g_esp_oof_arrows = false;
	bool g_esp_money = false;
	bool g_esp_ping = false;
	bool g_esp_name_gradient = false;
	bool g_esp_name_gradient_anim_left = false;
	bool g_esp_name_gradient_anim_right = false;
	bool g_esp_money_gradient = true;
	bool g_esp_ping_gradient = true;
	bool g_esp_weapon_gradient_anim_left = false;
	bool g_esp_weapon_gradient_anim_right = false;
	bool g_esp_weapon_glow = false;
	bool g_esp_weapon_glow_gradient = false;
	bool g_esp_name_glow = false;
	bool g_esp_name_glow_gradient = false;
	bool g_esp_money_glow = false;
	bool g_esp_money_glow_gradient = false;
	bool g_esp_ping_glow = false;
	bool g_esp_ping_glow_gradient = false;
	bool g_esp_money_gradient_anim_left = false;
	bool g_esp_money_gradient_anim_right = false;
	bool g_esp_ping_gradient_anim_left = false;
	bool g_esp_ping_gradient_anim_right = false;
	bool g_esp_bullet_tracer = false;
	bool g_esp_hit_marker = false;
	bool g_esp_hit_sparks = false;
	bool g_esp_kill_sound = false;
	float g_esp_kill_sound_volume = 0.75f;
	int g_esp_kill_sound_index = 0;
	float g_esp_bullet_tracer_duration_sec = 1.5f;
	float g_esp_hit_marker_duration_sec = 1.5f;
	float g_esp_hit_sparks_duration_sec = 0.55f;
	int g_esp_hit_sparks_count = 26;
	float g_esp_hit_sparks_spread = 1.0f;
	float g_esp_color_snaplines[4] = { 1.f, 1.f, 1.f, 1.f };
	float g_esp_color_circle[4] = { 1.f, 1.f, 1.f, 0.6f };
	float g_esp_color_arrows[4] = { 1.f, 1.f, 0.f, 1.f };
	float g_esp_color_money[4] = { 0.4f, 1.f, 0.4f, 1.f };
	float g_esp_color_ping[4] = { 0.6f, 0.8f, 1.f, 1.f };
	float g_esp_color_bullet_tracer[4] = { 1.f, 1.f, 1.f, 0.8f };
	float g_esp_color_money_grad[4] = { 0.1f, 0.5f, 0.1f, 1.f };
	float g_esp_color_ping_grad[4] = { 0.2f, 0.5f, 1.f, 1.f };
	float g_esp_color_name_grad[4] = { 1.f, 0.6f, 0.2f, 1.f };
	float g_esp_color_hit_marker[4] = { 1.f, 1.f, 1.f, 1.f };
	float g_esp_color_hit_marker_grad[4] = { 1.f, 0.2f, 0.2f, 1.f };
	float g_esp_color_hit_sparks[4] = { 0.20f, 0.95f, 1.00f, 1.f };
	float g_esp_color_hit_sparks_grad[4] = { 0.55f, 1.00f, 0.90f, 1.f };
	bool  g_esp_armor_flag_gradient = true;
	bool g_esp_armor_flag_gradient_anim_left = false;
	bool g_esp_armor_flag_gradient_anim_right = false;
	bool  g_esp_armor_flag_glow = false;
	bool  g_esp_armor_flag_glow_gradient = false;
	float g_esp_color_armor_flag[4] = { 1.f, 1.f, 1.f, 1.f };
	float g_esp_color_armor_flag_grad[4] = { 0.4f, 0.8f, 1.f, 1.f };
	bool g_esp_armor_flag_force = false;
	bool g_esp_device_enabled = false;
	bool g_esp_device_gradient_anim_left = false;
	bool g_esp_device_gradient_anim_right = false;
	float g_esp_color_device[4] = { 0.35f, 0.95f, 0.55f, 1.f };
	float g_esp_color_device_grad[4] = { 0.15f, 0.55f, 0.95f, 1.f };
	bool g_esp_switching = false;
	bool g_esp_switching_gradient = true;
	bool g_esp_switching_gradient_anim_left = false;
	bool g_esp_switching_gradient_anim_right = false;
	float g_esp_color_switching[4] = { 1.f, 0.85f, 0.35f, 1.f };
	float g_esp_color_switching_grad[4] = { 1.f, 0.45f, 0.15f, 1.f };
	bool g_kill_animated = false;
	float g_kill_fade_duration_sec = 1.5f;
	bool g_soul_animation = false;
	bool g_soul_gradient = true;
	bool g_soul_gradient_anim_left = false;
	bool g_soul_gradient_anim_right = false;
	float g_soul_color_top[4] = { 1.f, 0.55f, 0.2f, 1.f };
	float g_soul_color_bottom[4] = { 1.f, 0.25f, 0.65f, 1.f };
	float g_soul_appear_delay_sec = 0.f;
	float g_soul_lifetime_sec = 2.f;
	bool g_esp_smooth_elements = false;

	bool g_esp_hitbox_outline_fill = false;
	float g_esp_color_hitbox_fill[4] = { 1.f, 1.f, 1.f, 1.f };
	float g_esp_color_hitbox_fill_bottom[4] = { 1.f, 1.f, 1.f, 1.f };
	bool g_esp_chams_gradient_anim_left = false;
	bool g_esp_chams_gradient_anim_right = false;
	bool g_esp_hitbox_glow = false;
	float g_esp_glow_color[4] = { 1.f, 1.f, 1.f, 1.f };
	float g_esp_glow_color_bottom[4] = { 0.6f, 0.8f, 1.f, 1.f };
	bool g_esp_glow_gradient_anim_left = false;
	bool g_esp_glow_gradient_anim_right = false;
	float g_esp_glow_radius = 30.f;


	// --- Grenades (constants from luvon) ---
	static const int SMOKE_DURATION_MS = 20000;
	static const int MOLOTOV_DURATION_MS = 8000;
	static const uint64_t MOLOTOV_MAX_FLIGHT_MS = 3000; // радиус только если открылся за ≤3 сек полёта
	static const float MOLOTOV_MATCH_DIST = 2.0f;
	static const float SMOKE_FADE_IN_SEC = 0.3f;
	static const float SMOKE_FADE_OUT_SEC = 0.5f;
	static const float WEAPON_ICON_SIZE_PX = 14.f;
	static const float FLYING_GRENADE_ICON_SIZE_PX = 21.f;
	static const float SMOKE_ICON_SIZE_PX = 25.f;
	static const float SMOKE_ICON_OFFSET_UP = 28.f;
	static const float POS_EPS = 2.f;

	ImFont* g_esp_font_name = nullptr;
	ImFont* g_esp_font_hp = nullptr;
	ImFont* g_esp_font_weapons = nullptr;
	ImFont* g_esp_font_wicons = nullptr;

	static uint64_t now_ms()
	{
		return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	// Упрощённая матрица для чтения позиции гранаты
	namespace
	{
		Transform get_transform_info(mem::Memory* mem, uint64_t trans);
	}


	bool world_to_screen(const float* pos, float* out, const float* matrix, float width, float height)
	{
		float x = pos[0] * matrix[0] + pos[1] * matrix[4] + pos[2] * matrix[8] + matrix[12];
		float y = pos[0] * matrix[1] + pos[1] * matrix[5] + pos[2] * matrix[9] + matrix[13];
		float w = pos[0] * matrix[3] + pos[1] * matrix[7] + pos[2] * matrix[11] + matrix[15];
		if (w < 0.01f) return false;
		float inv_w = 1.0f / w;
		x *= inv_w;
		y *= inv_w;
		out[0] = (width * 0.5f) + (x * width * 0.5f);
		out[1] = (height * 0.5f) - (y * height * 0.5f);
		return true;
	}

	// Как в ааа: коррекция скелета по бедрам — если таз далеко от игрока, сдвигаем весь скелет к (p.x, p.y, p.z)
	static void skeleton_correct_by_hip(PlayerData& p_draw)
	{
		Skeleton& skel = p_draw.skeleton;
		if (skel.Hip.position[0] == 0 && skel.Hip.position[1] == 0 && skel.Hip.position[2] == 0) return;
		Transform* all[] = {
			&skel.Head, &skel.Neck, &skel.Spine, &skel.LeftShoulder, &skel.LeftUpperarm,
			&skel.LeftForearm, &skel.LeftHand, &skel.RightShoulder, &skel.RightUpperarm,
			&skel.RightForearm, &skel.RightHand, &skel.LeftUpLeg, &skel.LeftLeg,
			&skel.LeftFoot, &skel.LeftToeBase, &skel.RightUpLeg, &skel.RightLeg,
			&skel.RightFoot, &skel.RightToeBase
		};
		// A bone more than 2.5 m from the hips is garbage: drop it so no stray line is drawn.
		for (Transform* b : all)
		{
			float bx = b->position[0] - skel.Hip.position[0], by = b->position[1] - skel.Hip.position[1], bz = b->position[2] - skel.Hip.position[2];
			if (bx * bx + by * by + bz * bz > 2.5f * 2.5f) { b->position[0] = b->position[1] = b->position[2] = 0.f; }
		}
		for (int i = 0; i < ESP_MAX_BONE_COUNT; i++)
		{
			if (!p_draw.skeleton_data.valid[i]) continue;
			const float* b = p_draw.skeleton_data.bones[i];
			float bx = b[0] - skel.Hip.position[0], by = b[1] - skel.Hip.position[1], bz = b[2] - skel.Hip.position[2];
			if (bx * bx + by * by + bz * bz > 2.5f * 2.5f) p_draw.skeleton_data.valid[i] = false;
		}
		// Feet position is accurate now; only re-anchor a skeleton that is grossly off (crouch/lean move hips ~0.5 m).
		float dx = (std::abs)(skel.Hip.position[0] - p_draw.x);
		float dy = skel.Hip.position[1] - p_draw.y;
		float dz = (std::abs)(skel.Hip.position[2] - p_draw.z);
		if (dx <= 1.0f && dz <= 1.0f && dy >= -0.3f && dy <= 1.6f) return;
		float offset_x = p_draw.x - skel.Hip.position[0];
		float offset_y = p_draw.y - skel.Hip.position[1] + 0.9f;
		float offset_z = p_draw.z - skel.Hip.position[2];
		Transform* bones[] = {
			&skel.Head, &skel.Neck, &skel.Spine, &skel.LeftShoulder, &skel.LeftUpperarm,
			&skel.LeftForearm, &skel.LeftHand, &skel.RightShoulder, &skel.RightUpperarm,
			&skel.RightForearm, &skel.RightHand, &skel.Hip, &skel.LeftUpLeg, &skel.LeftLeg,
			&skel.LeftFoot, &skel.LeftToeBase, &skel.RightUpLeg, &skel.RightLeg,
			&skel.RightFoot, &skel.RightToeBase
		};
		for (int i = 0; i < 20; i++)
		{
			if (bones[i]->position[0] != 0 || bones[i]->position[1] != 0 || bones[i]->position[2] != 0)
			{
				bones[i]->position[0] += offset_x;
				bones[i]->position[1] += offset_y;
				bones[i]->position[2] += offset_z;
			}
		}
		for (int i = 0; i < ESP_MAX_BONE_COUNT; i++)
		{
			if (p_draw.skeleton_data.valid[i])
			{
				p_draw.skeleton_data.bones[i][0] += offset_x;
				p_draw.skeleton_data.bones[i][1] += offset_y;
				p_draw.skeleton_data.bones[i][2] += offset_z;
			}
		}
	}

	namespace
	{
		struct NetObjectList {
			uint64_t array = 0;
			int count = 0;
		};
		static NetObjectList get_net_objects(mem::Memory* mem, uint64_t client_world);
	}

	void update_grenades(mem::Memory* mem)
	{
		static std::vector<GrenadeData> prev_grenades;

		if (!mem || !mem->IsReady() || !g_client_world)
		{
			prev_grenades.clear();
			return;
		}

		std::vector<GrenadeData> current;
		NetObjectList objs = get_net_objects(mem, g_client_world);
		if (objs.array && objs.count > 0)
		{
			for (int i = 0; i < objs.count; i++)
			{
				uint64_t obj = 0;
				if (!mem->Read(objs.array + 0x20 + i * 8, &obj, sizeof(obj)) || obj < 0x10000) continue;
				uint64_t klass = 0;
				if (!mem->Read(obj, &klass, sizeof(klass))) continue;

				GrenadeData gd;
				if (klass == s_grenade_klass)
				{
					// tqt → geu.hezq (WeaponId).
					uint64_t info = 0;
					mem->Read(obj + Offsets::Grenade_::Info, &info, sizeof(info));
					if (info) mem->Read(info + Offsets::GrenadeInfo_::WeaponId, &gd.id, sizeof(uint8_t));
					uint64_t trans_part = 0;
					if (mem->Read(obj + Offsets::Grenade_::TransformPart, &trans_part, sizeof(trans_part)) && trans_part)
					{
						// Transform part interface — try reading transform from it
						uint64_t trans = 0;
						// ymr — интерфейс, смещение Transform для реализации не установлено.
						constexpr uintptr_t transformOffset = Offsets::Unresolved;
						if (transformOffset != Offsets::Unresolved)
							mem->Read(trans_part + transformOffset, &trans, sizeof(trans));
						if (trans)
						{
							Transform t = get_transform_info(mem, trans);
							gd.x = t.position[0]; gd.y = t.position[1]; gd.z = t.position[2];
						}
					}
					current.push_back(gd);
				}
				else if (klass == s_grenade_col_klass)
				{
					// jpd → xqs.WeaponId и ztw.mckx.
					uint64_t aih = 0;
					mem->Read(obj + Offsets::GrenadeCollision_::Info, &aih, sizeof(aih));
					if (aih) mem->Read(aih + 0x18, &gd.id, sizeof(uint8_t));
					uint64_t uyb = 0;
					if (mem->Read(obj + Offsets::GrenadeCollision_::Transform, &uyb, sizeof(uyb)) && uyb)
					{
						uint64_t trans = 0;
						mem->Read(uyb + 0x18, &trans, sizeof(trans));
						if (trans)
						{
							Transform t = get_transform_info(mem, trans);
							gd.x = t.position[0]; gd.y = t.position[1]; gd.z = t.position[2];
						}
					}
					current.push_back(gd);
				}
			}
		}

		g_grenades = current;
		if (!current.empty())
			Console::Log("[grenades] count=%d", (int)current.size());

		uint64_t t = now_ms();
		struct ActiveMolotov { float x, y, z; uint64_t birth_ms; };
		static std::vector<ActiveMolotov> active_molotovs;

		active_molotovs.erase(
			std::remove_if(active_molotovs.begin(), active_molotovs.end(),
				[t](const ActiveMolotov& a) { return (t - a.birth_ms) > 15000; }),
			active_molotovs.end());

		for (const auto& c : current)
		{
			if (!is_molotov_grenade(c.id)) continue;
			bool found = false;
			for (auto& a : active_molotovs)
			{
				float dx = c.x - a.x, dy = c.y - a.y, dz = c.z - a.z;
				if (dx * dx + dy * dy + dz * dz < MOLOTOV_MATCH_DIST * MOLOTOV_MATCH_DIST)
				{
					a.x = c.x; a.y = c.y; a.z = c.z; found = true; break;
				}
			}
			if (!found)
				active_molotovs.push_back({ c.x, c.y, c.z, t });
		}

		for (const auto& p : prev_grenades)
		{
			bool still_present = false;
			for (const auto& c : current)
			{
				if (std::abs(c.x - p.x) < POS_EPS && std::abs(c.y - p.y) < POS_EPS && std::abs(c.z - p.z) < POS_EPS)
				{
					still_present = true; break;
				}
			}
			if (!still_present)
			{
				if (is_smoke_grenade(p.id))
				{
					DeployedSmokeData ds;
					ds.x = p.x; ds.y = p.y; ds.z = p.z;
					ds.added_ms = t; ds.id = p.id;
					g_deployed_smokes.push_back(ds);
				}
				else if (is_molotov_grenade(p.id))
				{
					size_t best = (size_t)-1;
					float best_d2 = MOLOTOV_MATCH_DIST * MOLOTOV_MATCH_DIST;
					for (size_t i = 0; i < active_molotovs.size(); i++)
					{
						float dx = p.x - active_molotovs[i].x, dy = p.y - active_molotovs[i].y, dz = p.z - active_molotovs[i].z;
						float d2 = dx * dx + dy * dy + dz * dz;
						if (d2 < best_d2) { best_d2 = d2; best = i; }
					}
					uint64_t flight_ms = (best != (size_t)-1) ? (t - active_molotovs[best].birth_ms) : 99999;
					if (best != (size_t)-1)
						active_molotovs.erase(active_molotovs.begin() + best);
					if (flight_ms <= MOLOTOV_MAX_FLIGHT_MS)
					{
						DeployedMolotovData dm;
						dm.x = p.x; dm.y = p.y; dm.z = p.z;
						dm.added_ms = t; dm.id = p.id;
						g_deployed_molotovs.push_back(dm);
					}
				}
			}
		}

		g_deployed_smokes.erase(
			std::remove_if(g_deployed_smokes.begin(), g_deployed_smokes.end(),
				[t](const DeployedSmokeData& d) { return (t - d.added_ms) >= SMOKE_DURATION_MS; }),
			g_deployed_smokes.end());
		g_deployed_molotovs.erase(
			std::remove_if(g_deployed_molotovs.begin(), g_deployed_molotovs.end(),
				[t](const DeployedMolotovData& d) { return (t - d.added_ms) >= MOLOTOV_DURATION_MS; }),
			g_deployed_molotovs.end());

		float R_smoke = (g_esp_smoke_radius_m < 1.f) ? 1.f : (g_esp_smoke_radius_m > 15.f) ? 15.f : g_esp_smoke_radius_m;
		float R_molotov = (g_esp_molotov_radius_m < 1.f) ? 1.f : (g_esp_molotov_radius_m > 15.f) ? 15.f : g_esp_molotov_radius_m;
		float sum_r = R_smoke + R_molotov;
		g_deployed_molotovs.erase(
			std::remove_if(g_deployed_molotovs.begin(), g_deployed_molotovs.end(),
				[&](const DeployedMolotovData& dm) {
					for (const auto& ds : g_deployed_smokes)
					{
						float dx = dm.x - ds.x, dy = dm.y - ds.y, dz = dm.z - ds.z;
						if (dx * dx + dy * dy + dz * dz <= sum_r * sum_r) return true;
					}
					return false;
				}),
			g_deployed_molotovs.end());

		prev_grenades = std::move(current);
	}

	// --- Hitbox (перенос из ааа): каркас OBB и капсул ---
	static inline Vec3 vec3(float x, float y, float z) { Vec3 v = { x, y, z }; return v; }
	static inline Vec3 operator+(Vec3 a, Vec3 b) { return vec3(a.x + b.x, a.y + b.y, a.z + b.z); }
	static inline Vec3 operator-(Vec3 a, Vec3 b) { return vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
	static inline Vec3 operator*(Vec3 v, float s) { return vec3(v.x * s, v.y * s, v.z * s); }
	static inline float vec3_mag(Vec3 v) { return std::sqrt(v.x*v.x + v.y*v.y + v.z*v.z); }
	static inline float vec3_dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
	static inline Vec3 vec3_cross(Vec3 a, Vec3 b) { return vec3(a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x); }
	static inline Vec3 vec3_normalize(Vec3 v) { float m = vec3_mag(v); if (m < 0.0001f) return v; return v * (1.f / m); }
	static inline Vec3 quat_mul_vec3(const Quat& q, Vec3 v) {
		float x = q.x * 2.f, y = q.y * 2.f, z = q.z * 2.f;
		float xx = q.x * x, yy = q.y * y, zz = q.z * z, xy = q.x * y, xz = q.x * z, yz = q.y * z;
		float wx = q.w * x, wy = q.w * y, wz = q.w * z;
		return vec3(
			(1.f - (yy + zz)) * v.x + (xy - wz) * v.y + (xz + wy) * v.z,
			(xy + wz) * v.x + (1.f - (xx + zz)) * v.y + (yz - wx) * v.z,
			(xz - wy) * v.x + (yz + wx) * v.y + (1.f - (xx + yy)) * v.z
		);
	}
	static bool world_to_screen_vec3(const float* matrix, float width, float height, Vec3 pos, ImVec2& out) {
		float s[2];
		float p[3] = { pos.x, pos.y, pos.z };
		if (!world_to_screen(p, s, matrix, width, height)) return false;
		out.x = s[0]; out.y = s[1]; return true;
	}

	// Как в ааа: голова — капсула с двумя кружками и закруглениями
	static const float g_head_radius = 0.100f;
	static const float g_head_height = 0.300f;
	static const float g_head_offset_y = 0.100f;

	struct HitboxDef { int bone; int type; Vec3 center; Vec3 size; int direction; };
	static const HitboxDef g_hitboxDefs[] = {
		{0, 1, {0.0000f, 0.1000f, 0.0000f}, {0.115f, 0.23f, 0.115f}, 1},
		{1, 1, {0.0000f, 0.0560f, -0.0230f}, {0.0776f, 0.1934f, 0.0776f}, 1},
		{3, 0, {0.0000f, -0.0100f, 0.0014f}, {0.3254f, 0.1884f, 0.2497f}, 0},
		{4, 0, {0.0000f, 0.1167f, 0.0013f}, {0.3654f, 0.2567f, 0.2315f}, 0},
		{5, 1, {-0.0933f, -0.0125f, 0.0000f}, {0.0926f, 0.2486f, 0.0926f}, 0},
		{6, 1, {-0.1420f, 0.0000f, 0.0000f}, {0.0700f, 0.3124f, 0.0700f}, 0},
		{7, 1, {-0.1141f, 0.0000f, -0.0000f}, {0.0600f, 0.3460f, 0.0600f}, 0},
		{8, 0, {-0.0466f, -0.0140f, -0.0090f}, {0.1511f, 0.0798f, 0.0994f}, 0},
		{9, 1, {0.0933f, 0.0162f, -0.0000f}, {0.0926f, 0.2486f, 0.0926f}, 0},
		{10, 1, {0.1141f, -0.0000f, -0.0001f}, {0.0600f, 0.3460f, 0.0600f}, 0},
		{11, 1, {0.1420f, -0.0000f, -0.0000f}, {0.0700f, 0.3124f, 0.0700f}, 0},
		{12, 0, {0.0466f, 0.0186f, 0.0090f}, {0.1511f, 0.0798f, 0.0994f}, 0},
		{13, 0, {0.0000f, 0.0000f, 0.0002f}, {0.3390f, 0.1367f, 0.2543f}, 0},
		{14, 1, {-0.2156f, 0.0067f, 0.0103f}, {0.0980f, 0.5744f, 0.0980f}, 0},
		{15, 1, {-0.2059f, -0.0079f, 0.0000f}, {0.0830f, 0.5760f, 0.0830f}, 0},
		{17, 0, {0.0419f, 0.0227f, -0.0019f}, {0.2887f, 0.0876f, 0.1218f}, 0},
		{18, 1, {0.2156f, 0.0067f, -0.0103f}, {0.0980f, 0.5744f, 0.0980f}, 0},
		{19, 1, {0.2059f, -0.0079f, 0.0000f}, {0.0830f, 0.5760f, 0.0830f}, 0},
		{21, 0, {-0.0374f, -0.0299f, 0.0025f}, {0.2887f, 0.0876f, 0.1218f}, 0},
	};

	static HitboxData get_real_hitboxes(const SkeletonData& skeleton) {
		HitboxData data = {};
		if (!skeleton.has_data) return data;
		const int numDefs = (int)(sizeof(g_hitboxDefs) / sizeof(g_hitboxDefs[0]));
		for (int i = 0; i < numDefs && data.count < ESP_MAX_HITBOX_COUNT; i++) {
			const HitboxDef& def = g_hitboxDefs[i];
			if (def.bone < 0 || def.bone >= ESP_MAX_BONE_COUNT || !skeleton.valid[def.bone]) continue;
			Hitbox& hb = data.hitboxes[data.count];
			hb.bone = def.bone;
			hb.type = def.type;
			hb.center = def.center;
			hb.size = def.size;
			hb.direction = def.direction;
			if (def.bone == 0) {
				hb.size.x = g_head_radius;
				hb.size.z = g_head_radius;
				hb.size.y = g_head_height;
				hb.center.y = g_head_offset_y;
			}
			hb.valid = true;
			data.count++;
		}
		data.has_data = (data.count > 0);
		return data;
	}

	static void draw_hitbox_obbs(ImDrawList* draw, const float* matrix, float screen_w, float screen_h, Vec3 pos, const Quat& rot, Vec3 center, Vec3 size, ImU32 col) {
		Vec3 halfSize = vec3(size.x * 0.5f, size.y * 0.5f, size.z * 0.5f);
		Vec3 corners[8] = {
			vec3(-halfSize.x, -halfSize.y, -halfSize.z), vec3(halfSize.x, -halfSize.y, -halfSize.z),
			vec3(halfSize.x, halfSize.y, -halfSize.z), vec3(-halfSize.x, halfSize.y, -halfSize.z),
			vec3(-halfSize.x, -halfSize.y, halfSize.z), vec3(halfSize.x, -halfSize.y, halfSize.z),
			vec3(halfSize.x, halfSize.y, halfSize.z), vec3(-halfSize.x, halfSize.y, halfSize.z)
		};
		ImVec2 screenCorners[8];
		bool visible[8];
		for (int i = 0; i < 8; i++) {
			Vec3 worldCorner = pos + quat_mul_vec3(rot, center + corners[i]);
			visible[i] = world_to_screen_vec3(matrix, screen_w, screen_h, worldCorner, screenCorners[i]);
		}
		auto draw_line = [&](int i, int j) {
			if (visible[i] && visible[j]) draw->AddLine(screenCorners[i], screenCorners[j], col, 1.0f);
		};
		draw_line(0, 1); draw_line(1, 2); draw_line(2, 3); draw_line(3, 0);
		draw_line(4, 5); draw_line(5, 6); draw_line(6, 7); draw_line(7, 4);
		draw_line(0, 4); draw_line(1, 5); draw_line(2, 6); draw_line(3, 7);
	}

	// Объёмная голова: сфера из широтных колец + меридианов (не один плоский круг)
	static void draw_sphere_wireframe(ImDrawList* draw, const float* matrix, float screen_w, float screen_h, Vec3 center, float radius, const Quat& orient, ImU32 color, int segments = 16) {
		Vec3 up = quat_mul_vec3(orient, vec3(0, 1, 0));
		float up_len = vec3_mag(up);
		if (up_len < 0.0001f) up = vec3(0, 1, 0); else up = up * (1.f / up_len);
		Vec3 right = vec3_cross(up, vec3(0, 0, 1));
		float r_len = vec3_mag(right);
		if (r_len < 0.0001f) right = vec3_cross(up, vec3(1, 0, 0));
		right = vec3_normalize(right);
		Vec3 fwd = vec3_normalize(vec3_cross(right, up));
		const float two_pi = 6.283185307f;
		// Широтные кольца (параллели)
		float lat_angles[] = { 0.52f, 1.05f, 1.57f, 2.09f, 2.62f };
		for (float lat : lat_angles) {
			float cy = radius * std::cos(lat);
			float r = radius * std::sin(lat);
			if (r < 0.001f) continue;
			Vec3 ring_center = center + (up * cy);
			ImVec2 prev_scr;
			bool prev_ok = false;
			for (int i = 0; i <= segments; i++) {
				float a = (float)i / (float)segments * two_pi;
				Vec3 pt = ring_center + (right * (std::cos(a) * r)) + (fwd * (std::sin(a) * r));
				ImVec2 scr;
				if (world_to_screen_vec3(matrix, screen_w, screen_h, pt, scr)) {
					if (prev_ok) draw->AddLine(prev_scr, scr, color, 1.0f);
					prev_scr = scr; prev_ok = true;
				} else prev_ok = false;
			}
		}
		// Меридианы (полукруги от полюса к полюсу)
		int meridians = 6;
		for (int m = 0; m < meridians; m++) {
			float phi = (float)m / (float)meridians * two_pi;
			Vec3 axis = (right * std::cos(phi)) + (fwd * std::sin(phi));
			ImVec2 prev_scr;
			bool prev_ok = false;
			for (int i = 0; i <= segments; i++) {
				float theta = (float)i / (float)segments * 3.14159265f;
				Vec3 pt = center + (axis * (radius * std::sin(theta))) + (up * (radius * std::cos(theta)));
				ImVec2 scr;
				if (world_to_screen_vec3(matrix, screen_w, screen_h, pt, scr)) {
					if (prev_ok) draw->AddLine(prev_scr, scr, color, 1.0f);
					prev_scr = scr; prev_ok = true;
				} else prev_ok = false;
			}
		}
	}

	// Капсула 1 в 1 как в ааа: два основных кружка + доп. круги для закругления концов + 4 продольные линии
	static void draw_capsule_segment_wireframe(ImDrawList* draw, const float* matrix, float screen_w, float screen_h, Vec3 from, Vec3 to, float r1, float r2, ImU32 color, int segments = 24) {
		Vec3 d = to - from;
		float len = vec3_mag(d);
		Vec3 dir = (len < 0.0001f) ? vec3(0, 1, 0) : vec3(d.x / len, d.y / len, d.z / len);
		Vec3 right = vec3_normalize(vec3_cross(dir, (std::abs(dir.y) < 0.99f) ? vec3(0, 1, 0) : vec3(1, 0, 0)));
		Vec3 forward = vec3_normalize(vec3_cross(right, dir));
		const float two_pi = 6.283185307f;
		auto draw_circle = [&](Vec3 center, Vec3 u, Vec3 v, float r) {
			ImVec2 prev_scr;
			bool prev_ok = false;
			for (int i = 0; i <= segments; i++) {
				float a = (float)i / (float)segments * two_pi;
				Vec3 pt = center + vec3(u.x * (std::cos(a) * r) + v.x * (std::sin(a) * r), u.y * (std::cos(a) * r) + v.y * (std::sin(a) * r), u.z * (std::cos(a) * r) + v.z * (std::sin(a) * r));
				ImVec2 scr;
				if (world_to_screen_vec3(matrix, screen_w, screen_h, pt, scr)) {
					if (prev_ok) draw->AddLine(prev_scr, scr, color, 1.0f);
					prev_scr = scr; prev_ok = true;
				} else prev_ok = false;
			}
		};
		// Два основных кружка (торцы капсулы)
		draw_circle(from, right, forward, r1);
		draw_circle(to, right, forward, r2);
		// Доп. круги для закругления концов (плоскость u,v = 4 аргумента)
		draw_circle(from, dir, forward, r1);
		draw_circle(from, dir, right, r1);
		draw_circle(to, dir, forward, r2);
		draw_circle(to, dir, right, r2);
		// Ещё круги по диагоналям
		Vec3 diag1 = vec3_normalize(vec3(right.x + forward.x, right.y + forward.y, right.z + forward.z));
		Vec3 diag2 = vec3_normalize(vec3(right.x - forward.x, right.y - forward.y, right.z - forward.z));
		draw_circle(from, dir, diag2, r1);
		draw_circle(from, dir, diag1, r1);
		draw_circle(to, dir, diag2, r2);
		draw_circle(to, dir, diag1, r2);
		// 4 продольные линии
		if (len >= 0.01f) {
			for (int i = 0; i < 4; i++) {
				float a = (float)i / 4.0f * two_pi;
				Vec3 off = vec3(right.x * std::cos(a) + forward.x * std::sin(a), right.y * std::cos(a) + forward.y * std::sin(a), right.z * std::cos(a) + forward.z * std::sin(a));
				ImVec2 p1, p2;
				if (world_to_screen_vec3(matrix, screen_w, screen_h, vec3(from.x + off.x * r1, from.y + off.y * r1, from.z + off.z * r1), p1) &&
					world_to_screen_vec3(matrix, screen_w, screen_h, vec3(to.x + off.x * r2, to.y + off.y * r2, to.z + off.z * r2), p2))
					draw->AddLine(p1, p2, color, 1.0f);
			}
		}
	}

		static void draw_hitboxes(ImDrawList* draw, const float* matrix, float screen_w, float screen_h, const SkeletonData& skel, const HitboxData& hitboxes, ImU32 color) {
		if (!skel.has_data || !hitboxes.has_data) return;
		for (int i = 0; i < hitboxes.count; i++) {
			const Hitbox& hb = hitboxes.hitboxes[i];
			if (!hb.valid || hb.bone < 0 || hb.bone >= ESP_MAX_BONE_COUNT || !skel.valid[hb.bone]) continue;
			Vec3 bonePos = { skel.bones[hb.bone][0], skel.bones[hb.bone][1], skel.bones[hb.bone][2] };
			const Quat& boneRot = skel.boneRotations[hb.bone];
			if (hb.type == 0) {
				draw_hitbox_obbs(draw, matrix, screen_w, screen_h, bonePos, boneRot, hb.center, hb.size, color);
			} else {
				// type 1: капсула (голова и конечности) — два кружка + закругления + соединения, как в ааа
				float radius = hb.size.x;
				float height = hb.size.y;
				float halfH = (height - (radius * 2.0f)) * 0.5f;
				if (halfH < 0.001f) halfH = 0.001f;
				Vec3 halfAxis = (hb.direction == 0) ? vec3(halfH, 0, 0) : ((hb.direction == 1) ? vec3(0, halfH, 0) : vec3(0, 0, halfH));
				Vec3 from = bonePos + quat_mul_vec3(boneRot, hb.center - halfAxis);
				Vec3 to = bonePos + quat_mul_vec3(boneRot, hb.center + halfAxis);
				draw_capsule_segment_wireframe(draw, matrix, screen_w, screen_h, from, to, radius, radius, color, 24);
			}
		}
	}

	// --- Clipper outline: convex hull of screen points, scale x100 for Path64
	static Path64 get_convex_hull_path(const std::vector<ImVec2>& points) {
		if (points.size() < 3) return Path64();
		std::vector<ImVec2> hull = points;
		std::sort(hull.begin(), hull.end(), [](const ImVec2& a, const ImVec2& b) {
			return a.x < b.x || (a.x == b.x && a.y < b.y);
		});
		auto cross = [](ImVec2 a, ImVec2 b, ImVec2 c) {
			return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
		};
		std::vector<ImVec2> res;
		for (size_t i = 0; i < hull.size(); ++i) {
			while (res.size() >= 2 && cross(res[res.size() - 2], res.back(), hull[i]) <= 0) res.pop_back();
			res.push_back(hull[i]);
		}
		for (int i = (int)hull.size() - 2, t = (int)res.size() + 1; i >= 0; i--) {
			while (res.size() >= (size_t)t && cross(res[res.size() - 2], res.back(), hull[i]) <= 0) res.pop_back();
			res.push_back(hull[i]);
		}
		if (!res.empty()) res.pop_back();
		Path64 path;
		for (const auto& p : res) path.push_back(Point64((int64_t)(p.x * 100.0), (int64_t)(p.y * 100.0)));
		return path;
	}

	static void get_hitbox_screen_points(const float* matrix, float screen_w, float screen_h, const Hitbox& hb, const SkeletonData& skel, std::vector<ImVec2>& out) {
		if (hb.bone < 0 || hb.bone >= ESP_MAX_BONE_COUNT || !skel.valid[hb.bone]) return;
		Vec3 bonePos = { skel.bones[hb.bone][0], skel.bones[hb.bone][1], skel.bones[hb.bone][2] };
		const Quat& boneRot = skel.boneRotations[hb.bone];
		if (hb.type == 0) {
			Vec3 halfSize = vec3(hb.size.x * 0.5f, hb.size.y * 0.5f, hb.size.z * 0.5f);
			Vec3 corners[8] = {
				vec3(-halfSize.x, -halfSize.y, -halfSize.z), vec3(halfSize.x, -halfSize.y, -halfSize.z),
				vec3(halfSize.x, halfSize.y, -halfSize.z), vec3(-halfSize.x, halfSize.y, -halfSize.z),
				vec3(-halfSize.x, -halfSize.y, halfSize.z), vec3(halfSize.x, -halfSize.y, halfSize.z),
				vec3(halfSize.x, halfSize.y, halfSize.z), vec3(-halfSize.x, halfSize.y, halfSize.z)
			};
			for (int i = 0; i < 8; i++) {
				Vec3 worldCorner = bonePos + quat_mul_vec3(boneRot, hb.center + corners[i]);
				ImVec2 scr;
				if (world_to_screen_vec3(matrix, screen_w, screen_h, worldCorner, scr)) out.push_back(scr);
			}
			return;
		}
		// type 1: капсула (голова и конечности) — те же точки, что и в chams exxx
		float radius = hb.size.x;
		float height = hb.size.y;
		float halfH = (height - (radius * 2.0f)) * 0.5f;
		if (halfH < 0.001f) halfH = 0.001f;
		Vec3 halfAxis = (hb.direction == 0) ? vec3(halfH, 0, 0) : ((hb.direction == 1) ? vec3(0, halfH, 0) : vec3(0, 0, halfH));
		Vec3 from = bonePos + quat_mul_vec3(boneRot, hb.center - halfAxis);
		Vec3 to = bonePos + quat_mul_vec3(boneRot, hb.center + halfAxis);
		Vec3 d = to - from;
		float len = vec3_mag(d);
		Vec3 dir = (len < 0.0001f) ? vec3(0, 1, 0) : vec3(d.x / len, d.y / len, d.z / len);
		Vec3 right = vec3_normalize(vec3_cross(dir, (std::abs(dir.y) < 0.99f) ? vec3(0, 1, 0) : vec3(1, 0, 0)));
		Vec3 forward = vec3_normalize(vec3_cross(right, dir));
		const float two_pi = 6.283185307f;
		auto add_hemisphere = [&](Vec3 capCenter, Vec3 poleDir) {
			Vec3 pole = capCenter + vec3(poleDir.x * radius, poleDir.y * radius, poleDir.z * radius);
			ImVec2 scr;
			if (world_to_screen_vec3(matrix, screen_w, screen_h, pole, scr)) out.push_back(scr);
			float angles[] = { 0.523599f, 1.0472f, 1.5708f };
			for (float phi : angles) {
				float ringR = radius * std::sin(phi);
				float along = radius * std::cos(phi);
				Vec3 center_ring = capCenter + vec3(poleDir.x * along, poleDir.y * along, poleDir.z * along);
				for (int i = 0; i < 24; i++) {
					float a = (float)i / 24.f * two_pi;
					Vec3 pt = center_ring + vec3(right.x * (std::cos(a) * ringR) + forward.x * (std::sin(a) * ringR), right.y * (std::cos(a) * ringR) + forward.y * (std::sin(a) * ringR), right.z * (std::cos(a) * ringR) + forward.z * (std::sin(a) * ringR));
					if (world_to_screen_vec3(matrix, screen_w, screen_h, pt, scr)) out.push_back(scr);
				}
			}
		};
		add_hemisphere(from, vec3(-dir.x, -dir.y, -dir.z));
		add_hemisphere(to, dir);
	}

	static uint32_t soul_mix32(uint32_t a, uint32_t b)
	{
		return a * 2246822519u + b * 3266489917u;
	}
	static float soul_u01(uint32_t salt, int a, int b)
	{
		uint32_t h = soul_mix32((uint32_t)a * 374761393u + (uint32_t)b, salt);
		return (float)(h & 0xFFFFFFu) * (1.f / 16777216.f);
	}
	static float soul_hitbox_volume_approx(const Hitbox& hb)
	{
		if (!hb.valid) return 0.f;
		if (hb.type == 0)
			return (std::max)(hb.size.x * hb.size.y * hb.size.z, 1e-4f);
		float r = hb.size.x;
		float h = hb.size.y;
		float cyl = 3.14159265f * r * r * (std::max)(h - 2.f * r, 0.01f);
		float sph = 4.1887902f * r * r * r;
		return (std::max)(cyl + sph, 1e-4f);
	}
	static void soul_strat_sample_obb(const Hitbox& hb, const SkeletonData& skel, uint32_t salt, int cell_ix, int cell_iy, int cell_iz, int nx, int ny, int nz, Vec3& out_w)
	{
		if (!hb.valid || hb.bone < 0 || hb.bone >= ESP_MAX_BONE_COUNT || !skel.valid[hb.bone]) {
			out_w = vec3(0.f, 0.f, 0.f);
			return;
		}
		Vec3 bonePos = { skel.bones[hb.bone][0], skel.bones[hb.bone][1], skel.bones[hb.bone][2] };
		const Quat& boneRot = skel.boneRotations[hb.bone];
		const float vol_pad = 1.09f;
		Vec3 halfSize = vec3(hb.size.x * 0.5f * vol_pad, hb.size.y * 0.5f * vol_pad, hb.size.z * 0.5f * vol_pad);
		float jx = (soul_u01(salt, cell_ix * 17, cell_iy) - 0.5f) * 1.15f;
		float jy = (soul_u01(salt, cell_iy * 31, cell_iz) - 0.5f) * 1.15f;
		float jz = (soul_u01(salt, cell_iz * 13, cell_ix) - 0.5f) * 1.15f;
		float fx = (((float)cell_ix + 0.5f + jx / (float)(nx > 0 ? nx : 1)) / (float)(nx > 0 ? nx : 1)) * 2.f - 1.f;
		float fy = (((float)cell_iy + 0.5f + jy / (float)(ny > 0 ? ny : 1)) / (float)(ny > 0 ? ny : 1)) * 2.f - 1.f;
		float fz = (((float)cell_iz + 0.5f + jz / (float)(nz > 0 ? nz : 1)) / (float)(nz > 0 ? nz : 1)) * 2.f - 1.f;
		Vec3 local = hb.center + vec3(fx * halfSize.x, fy * halfSize.y, fz * halfSize.z);
		float ox = (soul_u01(salt, cell_ix + 401, cell_iz) - 0.5f) * hb.size.x * 0.28f;
		float oy = (soul_u01(salt, cell_iy + 233, cell_ix) - 0.5f) * hb.size.y * 0.28f;
		float oz = (soul_u01(salt, cell_iz + 911, cell_iy) - 0.5f) * hb.size.z * 0.28f;
		local = local + vec3(ox, oy, oz);
		out_w = bonePos + quat_mul_vec3(boneRot, local);
	}
	static void soul_rand_point_obb_volume(const Hitbox& hb, const SkeletonData& skel, uint32_t salt, int idx, Vec3& out_w)
	{
		if (!hb.valid || hb.bone < 0 || hb.bone >= ESP_MAX_BONE_COUNT || !skel.valid[hb.bone]) {
			out_w = vec3(0.f, 0.f, 0.f);
			return;
		}
		Vec3 bonePos = { skel.bones[hb.bone][0], skel.bones[hb.bone][1], skel.bones[hb.bone][2] };
		const Quat& boneRot = skel.boneRotations[hb.bone];
		const float vol_pad = 1.12f;
		Vec3 halfSize = vec3(hb.size.x * 0.5f * vol_pad, hb.size.y * 0.5f * vol_pad, hb.size.z * 0.5f * vol_pad);
		float u0 = soul_u01(salt, idx, 1) * 2.f - 1.f;
		float u1 = soul_u01(salt, idx, 2) * 2.f - 1.f;
		float u2 = soul_u01(salt, idx, 3) * 2.f - 1.f;
		Vec3 local = hb.center + vec3(u0 * halfSize.x, u1 * halfSize.y, u2 * halfSize.z);
		out_w = bonePos + quat_mul_vec3(boneRot, local);
	}
	static void soul_strat_sample_capsule(const Hitbox& hb, const SkeletonData& skel, uint32_t salt, int ring_i, int n_rings, int disk_i, int n_disk, Vec3& out_w)
	{
		if (!hb.valid || hb.bone < 0 || hb.bone >= ESP_MAX_BONE_COUNT || !skel.valid[hb.bone]) {
			out_w = vec3(0.f, 0.f, 0.f);
			return;
		}
		Vec3 bonePos = { skel.bones[hb.bone][0], skel.bones[hb.bone][1], skel.bones[hb.bone][2] };
		const Quat& boneRot = skel.boneRotations[hb.bone];
		float radius = hb.size.x;
		float height = hb.size.y;
		float halfH = (height - (radius * 2.0f)) * 0.5f;
		if (halfH < 0.001f) halfH = 0.001f;
		Vec3 halfAxis = (hb.direction == 0) ? vec3(halfH, 0, 0) : ((hb.direction == 1) ? vec3(0, halfH, 0) : vec3(0, 0, halfH));
		Vec3 from = bonePos + quat_mul_vec3(boneRot, hb.center - halfAxis);
		Vec3 to = bonePos + quat_mul_vec3(boneRot, hb.center + halfAxis);
		Vec3 d = to - from;
		float len = vec3_mag(d);
		Vec3 dir = (len < 0.0001f) ? vec3(0, 1, 0) : vec3(d.x / len, d.y / len, d.z / len);
		Vec3 right = vec3_normalize(vec3_cross(dir, (std::abs(dir.y) < 0.99f) ? vec3(0, 1, 0) : vec3(1, 0, 0)));
		Vec3 forward = vec3_normalize(vec3_cross(right, dir));
		const float two_pi = 6.283185307f;
		float tr = ((float)ring_i + soul_u01(salt, ring_i * 3, disk_i)) / (float)((n_rings > 0) ? n_rings : 1);
		if (tr < 0.f) tr = 0.f;
		if (tr > 1.f) tr = 1.f;
		Vec3 seg = vec3(from.x + (to.x - from.x) * tr, from.y + (to.y - from.y) * tr, from.z + (to.z - from.z) * tr);
		float ang = ((float)disk_i + soul_u01(salt, disk_i + 9, ring_i)) / (float)((n_disk > 0) ? n_disk : 1) * two_pi;
		float rr = std::sqrt(soul_u01(salt, disk_i + 1, ring_i + 2)) * radius * (0.82f + 0.38f * soul_u01(salt, ring_i, disk_i + 5));
		if (soul_u01(salt, disk_i + 44, ring_i) < 0.14f)
			rr *= 1.18f;
		out_w = vec3(seg.x + right.x * std::cos(ang) * rr + forward.x * std::sin(ang) * rr,
			seg.y + right.y * std::cos(ang) * rr + forward.y * std::sin(ang) * rr,
			seg.z + right.z * std::cos(ang) * rr + forward.z * std::sin(ang) * rr);
		float nx = (soul_u01(salt, ring_i + 80, disk_i) - 0.5f) * radius * 0.14f;
		float ny = (soul_u01(salt, disk_i + 81, ring_i) - 0.5f) * radius * 0.14f;
		out_w = vec3(out_w.x + right.x * nx + forward.x * ny, out_w.y + right.y * nx + forward.y * ny, out_w.z + right.z * nx + forward.z * ny);
	}
	static void soul_rand_point_capsule_volume(const Hitbox& hb, const SkeletonData& skel, uint32_t salt, int idx, Vec3& out_w)
	{
		uint32_t h = soul_mix32(salt, (uint32_t)idx * 1009u);
		int n_rings = 6 + (int)(soul_u01(h, idx, 1) * 8.f);
		int n_disk = 6 + (int)(soul_u01(h, idx, 2) * 10.f);
		int ring_i = (int)(soul_u01(h, idx, 3) * (float)n_rings);
		if (ring_i >= n_rings) ring_i = n_rings - 1;
		int disk_i = (int)(soul_u01(h, idx, 4) * (float)n_disk);
		if (disk_i >= n_disk) disk_i = n_disk - 1;
		soul_strat_sample_capsule(hb, skel, h, ring_i, n_rings, disk_i, n_disk, out_w);
	}
	static const float k_soul_fade_in_sec = 0.28f;
	static float soul_fade_tail_sec()
	{
		return (g_kill_fade_duration_sec > 0.05f) ? g_kill_fade_duration_sec : 0.05f;
	}
	static float soul_timeline_total_sec()
	{
		float d = g_soul_appear_delay_sec;
		if (d < 0.f) d = 0.f;
		float life = (g_soul_lifetime_sec > 0.01f) ? g_soul_lifetime_sec : 0.01f;
		return d + k_soul_fade_in_sec + life + soul_fade_tail_sec();
	}
	static float soul_alpha_envelope_timeline(float elapsed, float delay, float fade_in, float lifetime, float fade_out)
	{
		float t0 = (delay > 0.f) ? delay : 0.f;
		float fi = (fade_in > 0.02f) ? fade_in : 0.02f;
		float t1 = t0 + fi;
		float life = (lifetime > 0.01f) ? lifetime : 0.01f;
		float t2 = t1 + life;
		float fo = (fade_out > 0.05f) ? fade_out : 0.05f;
		float t3 = t2 + fo;
		if (elapsed < t0) return 0.f;
		if (elapsed < t1) {
			float den = t1 - t0;
			if (den < 1e-5f) return 1.f;
			return (elapsed - t0) / den;
		}
		if (elapsed < t2) return 1.f;
		if (elapsed < t3) {
			float den = t3 - t2;
			if (den < 1e-5f) return 0.f;
			return 1.f - (elapsed - t2) / den;
		}
		return 0.f;
	}

	static void triangle_filled_gradient(ImDrawList* draw_list, const ImVec2& a, const ImVec2& b, const ImVec2& c,
		float y_min, float y_max, const float top[4], const float bottom[4], float alpha_scale = 1.f) {
		float inv_range = (y_max > y_min) ? (1.f / (y_max - y_min)) : 0.f;
		auto vert_color = [y_min, inv_range, top, bottom, alpha_scale](float y) {
			float t = (y - y_min) * inv_range;
			if (t < 0.f) t = 0.f; else if (t > 1.f) t = 1.f;
			float r = top[0] + (bottom[0] - top[0]) * t;
			float g = top[1] + (bottom[1] - top[1]) * t;
			float b_ = top[2] + (bottom[2] - top[2]) * t;
			float a_ = (top[3] + (bottom[3] - top[3]) * t) * alpha_scale;
			return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b_, a_));
		};
		const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
		draw_list->PrimReserve(3, 3);
		draw_list->PrimWriteIdx((ImDrawIdx)draw_list->_VtxCurrentIdx);
		draw_list->PrimWriteIdx((ImDrawIdx)(draw_list->_VtxCurrentIdx + 1));
		draw_list->PrimWriteIdx((ImDrawIdx)(draw_list->_VtxCurrentIdx + 2));
		draw_list->PrimWriteVtx(a, uv, vert_color(a.y));
		draw_list->PrimWriteVtx(b, uv, vert_color(b.y));
		draw_list->PrimWriteVtx(c, uv, vert_color(c.y));
	}

	static void draw_hitbox_outline_clipper(ImDrawList* draw, const float* matrix, float screen_w, float screen_h, const PlayerData& p, std::vector<glow_vertex>* out_glow, float alpha_scale = 1.f, const float* color_top_override = nullptr, const float* color_bottom_override = nullptr) {
		if (!p.has_skeleton || !p.skeleton_data.has_data || !draw) return;
		HitboxData hitboxes = get_real_hitboxes(p.skeleton_data);
		if (!hitboxes.has_data) return;
		Paths64 hitbox_hulls;
		std::vector<ImVec2> pts;
		for (int i = 0; i < hitboxes.count; i++) {
			const Hitbox& hb = hitboxes.hitboxes[i];
			if (!hb.valid) continue;
			pts.clear();
			get_hitbox_screen_points(matrix, screen_w, screen_h, hb, p.skeleton_data, pts);
			if (pts.size() < 3) continue;
			Path64 hull = get_convex_hull_path(pts);
			if (hull.size() >= 3) hitbox_hulls.push_back(hull);
		}
		if (hitbox_hulls.empty()) return;
		Paths64 silhouette = Union(hitbox_hulls, FillRule::NonZero);
		if (silhouette.empty()) return;

		// Default colors for chams gradient.
		const float* c_top = color_top_override ? color_top_override : g_esp_color_hitbox_fill;
		const float* c_bot = color_bottom_override ? color_bottom_override : g_esp_color_hitbox_fill_bottom;

		float sil_y_min = 1e9f, sil_y_max = -1e9f;
		for (const auto& path : silhouette) {
			for (const auto& pt : path) {
				float py = (float)pt.y / 100.0f;
				if (py < sil_y_min) sil_y_min = py;
				if (py > sil_y_max) sil_y_max = py;
			}
		}
		if (sil_y_max <= sil_y_min) sil_y_max = sil_y_min + 1.f;

		Paths64 triangles;
		const bool need_tri = (g_esp_hitbox_outline_fill && alpha_scale > 0.f) || (out_glow != nullptr) || (color_top_override && alpha_scale > 0.f);
		if (need_tri && Triangulate(silhouette, triangles, true) == TriangulateResult::success) {
			for (const auto& tri : triangles) {
				if (tri.size() != 3) continue;
				ImVec2 a((float)tri[0].x / 100.0f, (float)tri[0].y / 100.0f);
				ImVec2 b((float)tri[1].x / 100.0f, (float)tri[1].y / 100.0f);
				ImVec2 c((float)tri[2].x / 100.0f, (float)tri[2].y / 100.0f);
				if ((g_esp_hitbox_outline_fill || color_top_override) && alpha_scale > 0.f)
					triangle_filled_gradient(draw, a, b, c, sil_y_min, sil_y_max, c_top, c_bot, alpha_scale);
				if (out_glow) {
					out_glow->push_back({ a.x, a.y });
					out_glow->push_back({ b.x, b.y });
					out_glow->push_back({ c.x, c.y });
				}
			}
		}
	}

	// Прицел (px, py) внутри экранного бокса персонажа (голова–ноги, как чамс). Для hitsound — «хоть чуть на нём».
	static bool is_point_in_player_screen_box(const PlayerData& p, const float* matrix, float screen_w, float screen_h, float px, float py) {
		float feet[2], head[2];
		float w_feet[3] = { p.x, p.y, p.z };
		float w_head[3] = { p.x, p.y + 1.8f, p.z };
		if (!world_to_screen(w_feet, feet, matrix, screen_w, screen_h) || !world_to_screen(w_head, head, matrix, screen_w, screen_h))
			return false;
		float h = (std::abs)(head[1] - feet[1]);
		float w = h * 0.5f;
		if (h < 2.f) return false;
		float box_x = floorf(head[0] - w * 0.5f);
		float box_y = floorf(head[1]);
		float box_w = floorf(w);
		float box_h = floorf(feet[1] - head[1]);
		const float pad = 10.f; // запас пикселей, чтобы «чуть на нём» тоже считалось
		return px >= box_x - pad && px <= box_x + box_w + pad && py >= box_y - pad && py <= box_y + box_h + pad;
	}

	struct CachedSkeleton
	{
		Skeleton skeleton; SkeletonData data; float feet[3] = {}; bool valid = false;
		float sig[12] = {}; uint64_t sig_changed_at = 0; bool sig_init = false;
	};
	static std::unordered_map<uint64_t, CachedSkeleton> s_last_good_skeleton;

	static int s_dbg_skel_stage = 0;
	static int s_dbg_skel_count = 0;
	static float s_dbg_head[3] = {};

	namespace
	{
		static uint64_t resolve_klass(mem::Memory* mem, size_t unity_base, uintptr_t typeinfo_rva,
			bool log_client_world = false)
		{
			uint64_t klass = 0;
			size_t untranslated = 0;
			std::optional<bool> read;
			if (mem && mem->IsReady() && typeinfo_rva != Offsets::Unresolved)
				read = mem->Read(unity_base + typeinfo_rva, &klass, sizeof(klass),
					log_client_world ? &untranslated : nullptr);

			if (log_client_world)
			{
				struct ReadStatus
				{
					size_t base;
					uint64_t cr3;
					std::optional<bool> read;
					bool zero;
					bool translationFailed;
					bool operator==(const ReadStatus&) const = default;
				};
				const ReadStatus status{unity_base, mem ? mem->PinnedCr3() : 0,
					read, read == true && klass == 0, untranslated != 0};
				static std::optional<ReadStatus> previous;
				if (previous != status)
				{
					previous = status;
					const char* outcome = !read ? "not_attempted" : *read ? "ok" : "failed";
					const char* value = read == true ? (status.zero ? "0" : "nonzero") : "-";
					Console::LogDiagnostic(
						"ClientWorld: base=0x%zX cr3=0x%llX read=%s value=%s translation_failed=%d",
						status.base, static_cast<unsigned long long>(status.cr3),
						outcome, value, status.translationFailed ? 1 : 0);
				}
			}
			return klass;
		}

		uint64_t get_instance(mem::Memory* mem, uint64_t type_info_address, bool is_parent, uint32_t field_offset)
		{
			if (!mem || !mem->IsReady())
				return 0;
			uint64_t target_class = 0;
			if (!mem->Read(type_info_address, &target_class, sizeof(target_class)) || target_class < 0x10000)
				return 0;
			if (is_parent)
			{
				uint64_t parent = 0;
				if (mem->Read(target_class + Offsets::Il2CppSingleton_::Parent, &parent, sizeof(parent)) && parent >= 0x10000)
					target_class = parent;
			}
			uint64_t static_fields = 0;
			if (!mem->Read(target_class + Offsets::Il2CppSingleton_::StaticFields, &static_fields, sizeof(static_fields)) || static_fields < 0x10000)
				return 0;
			uint64_t instance = 0;
			if (!mem->Read(static_fields + field_offset, &instance, sizeof(instance)) || instance < 0x10000)
				return 0;
			return instance;
		}

		static uint64_t find_part_by_klass(mem::Memory* mem, uint64_t net_object, uint64_t target_klass)
		{
			if (!net_object || !target_klass || target_klass < 0x10000) return 0;
			// wjm.oivr → klb, первые четыре массива компонентов с +0x10, шаг 8.
			uint64_t wmz = 0;
			if (mem->Read(net_object + Offsets::NetParts_::Container, &wmz, sizeof(wmz)) && wmz >= 0x10000)
			{
				for (uint32_t arr_off = Offsets::NetParts_::PartArrays; arr_off <= 0x28; arr_off += 8)
				{
					uint64_t parr = 0;
					if (!mem->Read(wmz + arr_off, &parr, sizeof(parr)) || parr < 0x10000) continue;
					uint64_t len = 0;
					if (!mem->Read(parr + 0x18, &len, sizeof(len)) || len <= 0 || len > 64) continue;
					uint64_t elems[64] = {};
					if (!mem->Read(parr + 0x20, elems, len * 8)) continue;
					for (uint64_t i = 0; i < len; i++)
					{
						if (elems[i] < 0x10000) continue;
						uint64_t k = 0;
						if (mem->Read(elems[i], &k, sizeof(k)) && k == target_klass)
							return elems[i];
					}
				}
			}
			uint64_t rct = 0;
			if (!mem->Read(net_object + Offsets::NetObject_::Parts, &rct, sizeof(rct)) || !rct) return 0;
			uint64_t arr = 0;
			uint64_t count = 0;
			if (!mem->Read(rct + Offsets::Components_::Array, &arr, sizeof(arr))) return 0;
			if (arr && !mem->Read(arr + 0x18, &count, sizeof(count))) return 0;
			if (!arr) {
				uint64_t list = 0;
				mem->Read(rct + 0x10, &list, sizeof(list));
				if (!list) return 0;
				mem->Read(list + 0x10, &arr, sizeof(arr));
				int size = 0;
				mem->Read(list + 0x18, &size, sizeof(size));
				count = size;
			}
			if (!arr || count <= 0 || count > 32) return 0;
			for (uint64_t i = 0; i < count; i++)
			{
				uint64_t part = 0;
				if (!mem->Read(arr + 0x20 + i * 8, &part, sizeof(part)) || part < 0x10000) continue;
				uint64_t klass = 0;
				if (mem->Read(part, &klass, sizeof(klass)) && klass == target_klass)
					return part;
			}
			return 0;
		}

		static NetObjectList get_net_objects(mem::Memory* mem, uint64_t client_world)
		{
			NetObjectList r;
			if (!client_world) return r;
			uint64_t registry = 0;
			if (!mem->Read(client_world + Offsets::World_::Registry, &registry, sizeof(registry)) || registry < 0x10000) return r;
			uint64_t storage = 0;
			if (!mem->Read(registry + Offsets::Registry_::Storage, &storage, sizeof(storage)) || storage < 0x10000) return r;
			uint64_t sorted_list = 0;
			if (!mem->Read(storage + Offsets::Storage_::SortedList, &sorted_list, sizeof(sorted_list)) || sorted_list < 0x10000) return r;
			if (!mem->Read(sorted_list + Offsets::SortedList_::Array, &r.array, sizeof(r.array))) return {};
			if (!mem->Read(sorted_list + Offsets::SortedList_::Count, &r.count, sizeof(r.count))) return {};
			if (r.count < 0 || r.count > 512) r.count = 0;
			return r;
		}

		static bool klass_name_is(mem::Memory* mem, uint64_t klass, const char* want)
		{
			uint64_t name_ptr = 0;
			char n[32] = {};
			if (klass < 0x10000 || !mem->Read(klass + Offsets::Klass_::Name, &name_ptr, sizeof(name_ptr)) || name_ptr < 0x10000) return false;
			if (!mem->Read(name_ptr, n, sizeof(n) - 1)) return false;
			return strcmp(n, want) == 0;
		}

		// Finds a part by klass; if the TypeInfo slot is still an encoded token, confirms by class name and caches the klass.
		static uint64_t find_part_named(mem::Memory* mem, uint64_t net_object, uint64_t& klass_slot, const char* name)
		{
			// mof.cjqd, затем первые четыре массива klb.
			uint64_t arrays[5] = {};
			uint64_t rct = 0, wmz = 0;
			if (mem->Read(net_object + Offsets::Components_::Holder, &rct, sizeof(rct)) && rct >= 0x10000)
				mem->Read(rct + Offsets::Components_::Array, &arrays[0], sizeof(arrays[0]));
			if (mem->Read(net_object + Offsets::NetParts_::Container, &wmz, sizeof(wmz)) && wmz >= 0x10000)
				for (uint32_t i = 0; i < 4; i++) mem->Read(wmz + Offsets::NetParts_::PartArrays + i * 8, &arrays[1 + i], sizeof(arrays[1 + i]));
			for (uint64_t arr : arrays)
			{
				uint64_t len = 0;
				if (arr < 0x10000) continue;
				if (!mem->Read(arr + 0x18, &len, sizeof(len)) || len <= 0 || len > 64) continue;
				uint64_t elems[64] = {};
				if (!mem->Read(arr + 0x20, elems, len * 8)) continue;
				for (uint64_t i = 0; i < len; i++)
				{
					uint64_t k = 0;
					if (elems[i] < 0x10000 || !mem->Read(elems[i], &k, sizeof(k))) continue;
					if (k == klass_slot) return elems[i];
					if (klass_name_is(mem, k, name)) { klass_slot = k; return elems[i]; }
				}
			}
			return 0;
		}

		// WeaponIds holds static readonly WeaponId fields in declaration order; read their real Raw values from statics.
		static const char* const k_weapon_id_names[] = {
			"None", "G22", "USP", "P350", "Deagle", "Tec9", "F/S", "Berettas", "UMP45", "Akimbo Uzi",
			"MP7", "P90", "MP5", "MAC10", "VAL", "M4A1", "AKR", "AKR12", "M4", "M16",
			"FAMAS", "FN FAL", "AWM", "M40", "M110", "Mallard", "SM1014", "FabM", "M60", "SPAS",
			"Knife", "Hands", "HE Grenade", "Smoke", "Flash", "Molotov", "Incendiary", "Bomb", "Defuser", "Defuse Kit",
			"Vest", "Vest+Helmet"
		};
		static const char* s_weapon_name_by_raw[256] = {};
		static bool s_weapon_table_ready = false;

		static void build_weapon_table(mem::Memory* mem)
		{
			if (s_weapon_table_ready) return;
			uint64_t klass = resolve_klass(mem, Drawing::get_unity_base(), Offsets::TypeInfo::WeaponIds);
			uint64_t statics = 0;
			const int n = (int)(sizeof(k_weapon_id_names) / sizeof(k_weapon_id_names[0]));
			uint8_t raw[64] = {};
			if (klass < 0x10000 || (klass & 3) || !mem->Read(klass + Offsets::Klass_::StaticFields, &statics, sizeof(statics)) || statics < 0x10000) return;
			if (!mem->Read(statics, raw, n)) return;
			if (raw[1] == 0 && raw[2] == 0) return; // .cctor has not run yet
			for (int i = 0; i < n; i++) s_weapon_name_by_raw[raw[i]] = k_weapon_id_names[i];
			s_weapon_table_ready = true;
		}

		std::string get_player_weapon(mem::Memory* mem, uint64_t player_base, int* skin_out = nullptr)
		{
			if (skin_out) *skin_out = 0;
			if (!mem || !mem->IsReady() || player_base < 0x10000) return "";
			build_weapon_table(mem);
			uint64_t nrk = find_part_named(mem, player_base, s_weapon_part_klass, "nrk");
			if (!nrk) return "";
			uint64_t active_weapon = 0;
			if (!mem->Read(nrk + Offsets::Weapon_::ActiveWeapon, &active_weapon, sizeof(active_weapon)) || active_weapon < 0x10000) return "";
			uint8_t weapon_id = 0;
			if (!mem->Read(active_weapon + Offsets::WeaponInstance_::WeaponId, &weapon_id, sizeof(weapon_id))) return "";
			if (skin_out) mem->Read(active_weapon + Offsets::WeaponInstance_::SkinId, skin_out, sizeof(int));
			if (s_weapon_table_ready && s_weapon_name_by_raw[weapon_id]) return s_weapon_name_by_raw[weapon_id];
			if (!s_weapon_table_ready && weapon_id < sizeof(k_weapon_id_names) / sizeof(k_weapon_id_names[0])) return k_weapon_id_names[weapon_id];
			char buf[16];
			snprintf(buf, sizeof(buf), "W_%d", weapon_id);
			return buf;
		}

		// Glyph of the standoff2-weapon-icons font (so2 player::weapon_icon), keyed by raw WeaponId.
		static const char* so2_weapon_glyph(int id)
		{
			switch (id) {
			case 11: return "A"; case 12: return "B"; case 13: return "C";
			case 15: return "D"; case 16: return "E"; case 17: return "F"; case 18: return "G";
			case 32: return "H"; case 33: return "I"; case 34: return "J";
			case 35: return "K"; case 36: return "L"; case 37: return "M";
			case 42: return "N"; case 43: return "O"; case 44: return "P"; case 45: return "Q";
			case 46: return "R"; case 47: return "S"; case 48: return "T"; case 49: return "U";
			case 51: return "V"; case 52: return "W"; case 53: return "X";
			case 62: return "Y"; case 63: return "Z"; case 64: return "a"; case 65: return "b";
			case 70: return "0";
			case 91: return "c"; case 92: return "d"; case 93: return "e"; case 94: return "f"; case 95: return "g";
			default: return nullptr;
			}
		}

		// github.com/Ghopp3r/Standoff-2-Weapon-Icons-Font README char table, keyed by our WeaponIds display names
		// (raw ids come from the game's WeaponIds statics, so no hardcoded numbers here).
		static const char* weapon_glyph_for_name(const std::string& name, int skin_id = 0)
		{
			if (name == "Knife" && skin_id)
			{
				static char s_glyph[2] = {};
				for (const auto& k : k_knife_skin_glyphs)
					if (k.skin == skin_id) { s_glyph[0] = k.glyph; return s_glyph; }
			}
			static const struct { const char* name; const char* glyph; } k_glyphs[] = {
				{ "G22", "A" }, { "USP", "B" }, { "P350", "C" }, { "Deagle", "D" }, { "Tec9", "E" },
				{ "F/S", "F" }, { "Berettas", "G" }, { "UMP45", "H" }, { "Akimbo Uzi", "I" }, { "MP7", "J" },
				{ "P90", "K" }, { "MP5", "L" }, { "MAC10", "M" }, { "VAL", "N" }, { "M4A1", "O" },
				{ "AKR", "P" }, { "AKR12", "Q" }, { "M4", "R" }, { "M16", "S" }, { "FAMAS", "T" },
				{ "FN FAL", "U" }, { "AWM", "V" }, { "M40", "W" }, { "M110", "X" }, { "SM1014", "Y" },
				{ "FabM", "Z" }, { "M60", "a" }, { "SPAS", "b" }, { "Knife", "0" },
				{ "HE Grenade", "c" }, { "Smoke", "d" }, { "Flash", "e" }, { "Molotov", "f" }, { "Incendiary", "g" },
				{ "Bomb", "h" }, { "Defuser", "i" }, { "Defuse Kit", "i" },
			};
			if (name.empty()) return nullptr;
			if (name.rfind("W_", 0) == 0) return so2_weapon_glyph(atoi(name.c_str() + 2));
			for (const auto& g : k_glyphs) if (name == g.name) return g.glyph;
			return nullptr;
		}

		static std::string utf16_to_utf8(const wchar_t* w, int len)
		{
			if (len <= 0) return {};
			int need = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
			std::string out((size_t)need, '\0');
			WideCharToMultiByte(CP_UTF8, 0, w, len, out.data(), need, nullptr, nullptr);
			return out;
		}

		static std::string read_il2cpp_string(mem::Memory* mem, uint64_t str)
		{
			int len = 0;
			if (str < 0x10000 || !mem->Read(str + 0x10, &len, sizeof(len)) || len <= 0 || len > 64) return {};
			wchar_t buf[65] = {};
			if (!mem->Read(str + 0x14, buf, len * sizeof(wchar_t))) return {};
			return utf16_to_utf8(buf, len);
		}

		// Finds a managed array field (by element-type class name, e.g. "yfq[]") among the first few fields of a generic collection.
		static uint64_t find_array_field(mem::Memory* mem, uint64_t obj, const char* array_name, uint64_t* count_out)
		{
			for (uint32_t off = 0x10; off <= 0x38; off += 8)
			{
				uint64_t arr = 0, k = 0;
				if (!mem->Read(obj + off, &arr, sizeof(arr)) || arr < 0x10000 || (arr & 3)) continue;
				if (!mem->Read(arr, &k, sizeof(k)) || !klass_name_is(mem, k, array_name)) continue;
				if (count_out && !mem->Read(arr + 0x18, count_out, sizeof(*count_out))) return 0;
				return arr;
			}
			return 0;
		}

		static bool looks_like_hex_id(const std::string& s)
		{
			if (s.size() < 16) return false;
			for (char c : s) if (!isxdigit((unsigned char)c)) return false;
			return true;
		}

		// stn+0x14 List<hfo> holds per-actor payloads; foc carries two strings (account id + nickname).
		static uint64_t s_actor_card_klass = 0;
		static std::string read_actor_nickname(mem::Memory* mem, uint64_t actor)
		{
			uint64_t list = 0, items = 0;
			int size = 0;
			if (!mem->Read(actor + Offsets::ActorInfo_::Payloads, &list, sizeof(list)) || list < 0x10000) return {};
			if (!mem->Read(list + 0x10, &items, sizeof(items)) || items < 0x10000) return {};
			if (!mem->Read(list + 0x18, &size, sizeof(size)) || size <= 0 || size > 32) return {};
			uint64_t elems[32] = {};
			if (!mem->Read(items + 0x20, elems, size * 8)) return {};
			for (int i = 0; i < size; i++)
			{
				uint64_t k = 0;
				if (elems[i] < 0x10000 || !mem->Read(elems[i], &k, sizeof(k))) continue;
				if (k != s_actor_card_klass)
				{
					if (!klass_name_is(mem, k, "foc")) continue;
					s_actor_card_klass = k;
				}
				uint64_t s1 = 0, s2 = 0;
				mem->Read(elems[i] + Offsets::ActorCard_::String1, &s1, sizeof(s1));
				mem->Read(elems[i] + Offsets::ActorCard_::String2, &s2, sizeof(s2));
				std::string a = read_il2cpp_string(mem, s1), b = read_il2cpp_string(mem, s2);
				if (!a.empty() && !looks_like_hex_id(a)) return a;
				if (!b.empty() && !looks_like_hex_id(b)) return b;
			}
			return {};
		}

		// actor id -> nickname, from the newest world snapshot: world+0x18 aqn -> obn<yfq> -> yfq(max tick) -> dtq<wxr> -> stn.
		static std::unordered_map<uint8_t, std::string> s_actor_names;
		static std::unordered_map<uint8_t, std::string> s_actor_names_alt;
		static uint64_t s_actor_names_at = 0;

		static void refresh_actor_names(mem::Memory* mem)
		{
			uint64_t now = GetTickCount64();
			if (now - s_actor_names_at < 1000) return;
			s_actor_names_at = now;
			uint64_t aqn = 0, ring = 0;
			if (!mem->Read(g_client_world + Offsets::World_::Snapshots, &aqn, sizeof(aqn)) || aqn < 0x10000) return;
			if (!mem->Read(aqn + Offsets::SnapshotRing_::Ring, &ring, sizeof(ring)) || ring < 0x10000) return;
			uint64_t cap = 0;
			uint64_t snaps = find_array_field(mem, ring, "yfq[]", &cap);
			if (!snaps || cap <= 0 || cap > 512) return;
			std::vector<uint64_t> items((size_t)cap);
			if (!mem->Read(snaps + 0x20, items.data(), cap * 8)) return;
			uint64_t newest = 0;
			uint32_t best_tick = 0;
			for (uint64_t s : items)
			{
				uint32_t tick = 0;
				if (s < 0x10000 || !mem->Read(s + Offsets::WorldSnapshot_::Tick, &tick, sizeof(tick))) continue;
				if (!newest || tick > best_tick) { newest = s; best_tick = tick; }
			}
			if (!newest) return;
			uint64_t actors = 0;
			if (!mem->Read(newest + Offsets::WorldSnapshot_::Actors, &actors, sizeof(actors)) || actors < 0x10000) return;
			int count = 0;
			uint64_t arr = find_array_field(mem, actors, "wxr[]", nullptr);
			if (!arr) return;
			for (uint32_t off = 0x18; off <= 0x24; off += 4)
			{
				int c = 0;
				if (mem->Read(actors + off, &c, sizeof(c)) && c > 0 && c <= 64) { count = c; break; }
			}
			if (count <= 0) return;
			uint64_t elems[64] = {};
			if (!mem->Read(arr + 0x20, elems, count * 8)) return;
			std::unordered_map<uint8_t, std::string> names, names_alt;
			for (int i = 0; i < count; i++)
			{
				if (elems[i] < 0x10000) continue;
				uint8_t id = 0, id_alt = 0;
				uint64_t str = 0;
				mem->Read(elems[i] + Offsets::ActorInfo_::Id, &id, 1);
				mem->Read(elems[i] + 0x10, &id_alt, 1);
				std::string n = read_actor_nickname(mem, elems[i]);
				if (n.empty())
				{
					mem->Read(elems[i] + Offsets::ActorInfo_::AccountId, &str, sizeof(str));
					n = read_il2cpp_string(mem, str);
					if (n.size() > 8) n.resize(8);
				}
				if (n.empty()) continue;
				names[id] = n;
				names_alt[id_alt] = std::move(n);
			}
			if (!names.empty()) { s_actor_names.swap(names); s_actor_names_alt.swap(names_alt); }
		}

		static const std::string* find_actor_name(uint8_t owner)
		{
			auto it = s_actor_names.find(owner);
			if (it != s_actor_names.end()) return &it->second;
			auto it2 = s_actor_names_alt.find(owner);
			return it2 != s_actor_names_alt.end() ? &it2->second : nullptr;
		}

		// ---- Photon functions REMOVED (1.0.0: no Photon) ----

		// libunity.so 1.2.0 ARM64, RVA 0x5B00124–0x5B001A4.
		struct TransformMatrix { float position[4]; float rotation[4]; float scale[4]; };
		static_assert(sizeof(TransformMatrix) == 0x30);
		static_assert(offsetof(TransformMatrix, position) == Offsets::Transform_::Position);
		static_assert(offsetof(TransformMatrix, rotation) == 0x10 && offsetof(TransformMatrix, scale) == 0x20);

		static bool valid_guest_pointer(uint64_t address)
		{
			return address >= 0x10000 && address < (1ull << 47) && (address & 7) == 0;
		}

		static bool valid_transform_position(const float* position)
		{
			for (int i = 0; i < 3; ++i)
				if (!std::isfinite(position[i]) || std::abs(position[i]) > 10000.f) return false;
			return true;
		}

		static bool read_trs(mem::Memory* mem, uint64_t list, uint32_t index, TransformMatrix& trs)
		{
			constexpr uint32_t max_index = 1u << 20;
			if (index >= max_index) return false;
			const uint64_t entry = list + index * sizeof(TransformMatrix);
			if (!mem->Read(entry + Offsets::Transform_::Position, &trs, sizeof(trs))) return false;
			if (!valid_transform_position(trs.position)) return false;
			for (int i = 0; i < 3; ++i)
				if (!std::isfinite(trs.scale[i])) return false;
			float norm = 0.f;
			for (float q : trs.rotation) norm += q * q;
			return norm >= 0.9f && norm <= 1.1f;
		}

		// C# GetTransform(component): component+0x08 -> internalPtr, +0x1C -> gameObject, +0x1C -> componentList, +0x04 -> transform
		static uint64_t get_transform_from_component(mem::Memory* mem, uint64_t component)
		{
			if (!component || !mem || !mem->IsReady()) return 0;
			uint64_t internalPtr = 0;
			if (!mem->Read(component + Offsets::Camera_::NativePtr, &internalPtr, sizeof(internalPtr)) || !internalPtr) return 0;
			uint64_t gameObject = 0;
			if (!mem->Read(internalPtr + 0x1C, &gameObject, sizeof(gameObject)) || !gameObject) return 0;
			uint64_t componentList = 0;
			if (!mem->Read(gameObject + 0x1C, &componentList, sizeof(componentList)) || !componentList) return 0;
			uint64_t transform = 0;
			mem->Read(componentList + 0x04, &transform, sizeof(transform));
			return transform;
		}

		Transform get_transform_info(mem::Memory* mem, uint64_t trans)
		{
			if (!mem || !mem->IsReady() || !valid_guest_pointer(trans)) return {};
			Console::LogInitStage(Console::InitStage::Transform);
			uint64_t transObj = 0, matrix = 0, matrixList = 0, matrixIndices = 0;
			uint32_t index = 0;
			if (!mem->Read(trans + Offsets::TransformBone_::TransObj, &transObj, sizeof(transObj)) || !valid_guest_pointer(transObj)) return {};
			if (!mem->Read(transObj + Offsets::TransformBone_::Matrix, &matrix, sizeof(matrix)) || !valid_guest_pointer(matrix)) return {};
			if (!mem->Read(transObj + Offsets::TransformBone_::Index, &index, sizeof(index))) return {};
			if (!mem->Read(matrix + Offsets::TransformMatrix_::List, &matrixList, sizeof(matrixList)) || !valid_guest_pointer(matrixList)) return {};
			if (!mem->Read(matrix + Offsets::TransformMatrix_::Indices, &matrixIndices, sizeof(matrixIndices)) || !valid_guest_pointer(matrixIndices)) return {};

			TransformMatrix boneMatrix;
			if (!read_trs(mem, matrixList, index, boneMatrix)) return {};
			float gx = boneMatrix.position[0], gy = boneMatrix.position[1], gz = boneMatrix.position[2];
			float qx = boneMatrix.rotation[0], qy = boneMatrix.rotation[1], qz = boneMatrix.rotation[2], qw = boneMatrix.rotation[3];

			constexpr size_t max_depth = 256;
			uint32_t visited[max_depth];
			size_t depth = 0;
			while (true)
			{
				if (depth == max_depth || std::find(visited, visited + depth, index) != visited + depth) return {};
				visited[depth++] = index;
				int32_t parent = 0;
				if (!mem->Read(matrixIndices + index * sizeof(parent), &parent, sizeof(parent))) return {};
				if (parent < 0) break;
				index = static_cast<uint32_t>(parent);
				TransformMatrix tMatrix;
				if (!read_trs(mem, matrixList, index, tMatrix)) return {};
				float px = tMatrix.position[0], py = tMatrix.position[1], pz = tMatrix.position[2];
				float prx = tMatrix.rotation[0], pry = tMatrix.rotation[1], prz = tMatrix.rotation[2], prw = tMatrix.rotation[3];
				float sx = tMatrix.scale[0], sy = tMatrix.scale[1], sz = tMatrix.scale[2];
				float scaled_x = gx * sx, scaled_y = gy * sy, scaled_z = gz * sz;
				// parentRot * scaledPos (quat rotate vector)
				float qx2 = prx * 2.f, qy2 = pry * 2.f, qz2 = prz * 2.f;
				float xx = prx * qx2, yy = pry * qy2, zz = prz * qz2, xy = prx * qy2, xz = prx * qz2, yz = pry * qz2;
				float wx = prw * qx2, wy = prw * qy2, wz = prw * qz2;
				float rx = (1.f - (yy + zz)) * scaled_x + (xy - wz) * scaled_y + (xz + wy) * scaled_z;
				float ry = (xy + wz) * scaled_x + (1.f - (xx + zz)) * scaled_y + (yz - wx) * scaled_z;
				float rz = (xz - wy) * scaled_x + (yz + wx) * scaled_y + (1.f - (xx + yy)) * scaled_z;
				gx = rx + px; gy = ry + py; gz = rz + pz;
				// globalRot = parentRot * globalRot (quat * quat)
				float nqx = prw * qx + prx * qw + pry * qz - prz * qy;
				float nqy = prw * qy - prx * qz + pry * qw + prz * qx;
				float nqz = prw * qz + prx * qy - pry * qx + prz * qw;
				float nqw = prw * qw - prx * qx - pry * qy - prz * qz;
				qx = nqx; qy = nqy; qz = nqz; qw = nqw;
			}

			Transform result = { { gx, gy, gz }, { qx, qy, qz, qw } };
			if (!valid_transform_position(result.position)) return {};
			return result;
		}

		static const int MAX_BONE_COUNT = 64;

		// HumanBodyBones → Skeleton field mapping (Unity standard enum values)
		void fill_skeleton_from_bone(int bone_key, const Transform& t, Skeleton& out_skeleton)
		{
			using namespace Offsets::HumanBone;
			if      (bone_key == Head)      out_skeleton.Head = t;
			else if (bone_key == Neck)      out_skeleton.Neck = t;
			else if (bone_key == Spine)     out_skeleton.Spine = t;
			else if (bone_key == LShoulder) out_skeleton.LeftShoulder = t;
			else if (bone_key == LUpperArm) out_skeleton.LeftUpperarm = t;
			else if (bone_key == LLowerArm) out_skeleton.LeftForearm = t;
			else if (bone_key == LHand)     out_skeleton.LeftHand = t;
			else if (bone_key == RShoulder) out_skeleton.RightShoulder = t;
			else if (bone_key == RUpperArm) out_skeleton.RightUpperarm = t;
			else if (bone_key == RLowerArm) out_skeleton.RightForearm = t;
			else if (bone_key == RHand)     out_skeleton.RightHand = t;
			else if (bone_key == Hips)      out_skeleton.Hip = t;
			else if (bone_key == LUpperLeg) out_skeleton.LeftUpLeg = t;
			else if (bone_key == LLowerLeg) out_skeleton.LeftLeg = t;
			else if (bone_key == LFoot)     out_skeleton.LeftFoot = t;
			else if (bone_key == LToes)     out_skeleton.LeftToeBase = t;
			else if (bone_key == RUpperLeg) out_skeleton.RightUpLeg = t;
			else if (bone_key == RLowerLeg) out_skeleton.RightLeg = t;
			else if (bone_key == RFoot)     out_skeleton.RightFoot = t;
			else if (bone_key == RToes)     out_skeleton.RightToeBase = t;
		}

		bool get_skeleton_bones_impl(mem::Memory* mem, uint64_t player_base, Skeleton& out_skeleton, SkeletonData& out_skeleton_data)
		{
			memset(&out_skeleton, 0, sizeof(Skeleton));
			memset(&out_skeleton_data, 0, sizeof(SkeletonData));
			if (!mem || !mem->IsReady() || player_base < 0x10000) return false;

			// jgi (PlayerModel) -> +0x18 CharacterBindings -> +0x10 BonesDictionary : Dictionary<HumanBodyBones, Transform>
			uint64_t jgi = find_part_named(mem, player_base, s_player_model_klass, "jgi");
			s_dbg_skel_stage = 1;
			if (!jgi) return false;
			s_dbg_skel_stage = 2;
			uint64_t char_bindings = 0;
			if (!mem->Read(jgi + Offsets::PlayerModel_::CharBindings, &char_bindings, sizeof(char_bindings)) || char_bindings < 0x10000) return false;
			uint64_t bones_dict = 0;
			if (!mem->Read(char_bindings + Offsets::CharacterBindings_::BonesDictionary, &bones_dict, sizeof(bones_dict)) || bones_dict < 0x10000) return false;

			// SerializableDictionaryBase<HumanBodyBones, Transform>: after OnAfterDeserialize the data lives in
			// m_dict (+0x08, System.Collections.Generic.Dictionary) and m_keys/m_values are nulled.
			int keys[MAX_BONE_COUNT] = {};
			uint64_t values[MAX_BONE_COUNT] = {};
			int dict_count = 0;
			s_dbg_skel_stage = 3;
			uint64_t m_dict = 0;
			if (mem->Read(bones_dict + Offsets::BonesDictionary_::Dict, &m_dict, sizeof(m_dict)) && m_dict >= 0x10000)
			{
				uint64_t entries = 0;
				int count = 0;
				mem->Read(m_dict + Offsets::Dictionary_::Entries, &entries, sizeof(entries));
				mem->Read(m_dict + Offsets::Dictionary_::Count, &count, sizeof(count));
				if (entries >= 0x10000 && count > 0 && count <= MAX_BONE_COUNT)
				{
					struct Entry { int hash, next, key; uint64_t value; } e[MAX_BONE_COUNT];
					if (mem->Read(entries + 0x20, e, count * sizeof(Entry)))
						for (int i = 0; i < count; i++)
							if (e[i].hash >= 0) { keys[dict_count] = e[i].key; values[dict_count] = e[i].value; dict_count++; }
				}
			}
			if (dict_count == 0)
			{
				uint64_t keys_arr = 0, values_arr = 0;
				uint64_t keys_len = 0, values_len = 0;
				mem->Read(bones_dict + Offsets::BonesDictionary_::Keys, &keys_arr, sizeof(keys_arr));
				mem->Read(bones_dict + Offsets::BonesDictionary_::Values, &values_arr, sizeof(values_arr));
				if (keys_arr >= 0x10000 && values_arr >= 0x10000)
				{
					mem->Read(keys_arr + 0x18, &keys_len, sizeof(keys_len));
					mem->Read(values_arr + 0x18, &values_len, sizeof(values_len));
					uint64_t n = (keys_len < values_len) ? keys_len : values_len;
					if (n > 0 && n <= MAX_BONE_COUNT && mem->Read(keys_arr + 0x20, keys, n * 4) && mem->Read(values_arr + 0x20, values, n * 8))
						dict_count = static_cast<int>(n);
				}
			}
			s_dbg_skel_count = dict_count;
			if (dict_count <= 0) return false;
			s_dbg_skel_stage = 4;

			bool has_head_or_neck = false;
			for (int i = 0; i < dict_count; i++)
			{
				int bone_key = keys[i];
				uint64_t transform_ptr = values[i];
				if (bone_key < 0 || bone_key >= MAX_BONE_COUNT || transform_ptr < 0x10000) continue;

				Transform t = get_transform_info(mem, transform_ptr);
				bool valid = ((std::abs)(t.position[0]) > 0.001f || (std::abs)(t.position[1]) > 0.001f);
				out_skeleton_data.bones[bone_key][0] = t.position[0];
				out_skeleton_data.bones[bone_key][1] = t.position[1];
				out_skeleton_data.bones[bone_key][2] = t.position[2];
				out_skeleton_data.boneRotations[bone_key].x = t.rot[0];
				out_skeleton_data.boneRotations[bone_key].y = t.rot[1];
				out_skeleton_data.boneRotations[bone_key].z = t.rot[2];
				out_skeleton_data.boneRotations[bone_key].w = t.rot[3];
				out_skeleton_data.valid[bone_key] = valid;
				fill_skeleton_from_bone(bone_key, t, out_skeleton);
				if ((bone_key == Offsets::HumanBone::Head || bone_key == Offsets::HumanBone::Neck) && valid)
					has_head_or_neck = true;
				if (bone_key == Offsets::HumanBone::Head)
				{
					s_dbg_head[0] = t.position[0]; s_dbg_head[1] = t.position[1]; s_dbg_head[2] = t.position[2];
				}
			}
			out_skeleton_data.has_data = true;
			return has_head_or_neck;
		}
	}

	AimProbe g_aim_probe;

	static void quat_to_yaw_pitch(const float* q, float& yaw, float& pitch)
	{
		// Unity: forward = q * (0,0,1); yaw around Y, pitch around X (positive = looking down).
		float x = q[0], y = q[1], z = q[2], w = q[3];
		float fx = 2.f * (x * z + w * y), fy = 2.f * (y * z - w * x), fz = 1.f - 2.f * (x * x + y * y);
		yaw = atan2f(fx, fz) * 57.29578f;
		pitch = -asinf(fy < -1.f ? -1.f : (fy > 1.f ? 1.f : fy)) * 57.29578f;
	}

	// Read-only: shows which fields hold the view angles so the aimbot writes the right place.
	void update_aim_probe(mem::Memory* mem)
	{
		AimProbe& a = g_aim_probe;
		a.valid = false;
		if (!mem || !mem->IsReady() || !g_client_world || g_local_player < 0x10000) return;
		static uint64_t s_ios_klass = 0;
		uint64_t ios = find_part_named(mem, g_local_player, s_ios_klass, "ios");
		uint64_t eir = 0;
		if (ios && mem->Read(ios + Offsets::CameraComponent_::Rotation, &eir, sizeof(eir)) && eir >= 0x10000)
		{
			a.eir = eir;
			mem->Read(eir + Offsets::Rotation_::LookQuat, a.q1, sizeof(a.q1));
			mem->Read(eir + Offsets::Rotation_::BodyQuat, a.q2, sizeof(a.q2));
			quat_to_yaw_pitch(a.q1, a.q1_yaw, a.q1_pitch);
			quat_to_yaw_pitch(a.q2, a.q2_yaw, a.q2_pitch);
		}
		uint64_t xre = 0, owv = 0;
		if (mem->Read(g_client_world + Offsets::World_::InputHolder, &xre, sizeof(xre)) && xre >= 0x10000 &&
			mem->Read(xre + 0x10, &owv, sizeof(owv)) && owv >= 0x10000)
		{
			a.owv = owv;
			mem->Read(owv + 0x10, a.owv_raw, sizeof(a.owv_raw));
		}
		// Camera yaw/pitch from the view matrix forward row (m3, m7, m11).
		const float* m = g_view_matrix;
		float len = sqrtf(m[3] * m[3] + m[7] * m[7] + m[11] * m[11]);
		if (g_matrix_valid && len > 0.5f)
		{
			a.cam_yaw = atan2f(m[3], m[11]) * 57.29578f;
			a.cam_pitch = -asinf(m[7] / len) * 57.29578f;
		}
		a.valid = true;
	}

	// ---- Aimbot ----
	static bool camera_pos_from_matrix(const float* m, float* out);
	static bool segment_clear(const float* a, const float* b);
	bool g_aim_enabled = false;
	int g_aim_key = VK_XBUTTON2;
	float g_aim_fov = 10.f;
	float g_aim_smooth = 2.f;
	int g_aim_bone = 0; // 0 head, 1 neck, 2 chest
	bool g_aim_draw_fov = true;
	uint64_t g_aim_target = 0;

	static float wrap180(float a)
	{
		while (a > 180.f) a -= 360.f;
		while (a < -180.f) a += 360.f;
		return a;
	}

	// Unity Quaternion.Euler(pitch, yaw, 0) = Ry(yaw) * Rx(pitch); verified against eir+0x08 readings.
	static void euler_to_quat(float pitch_deg, float yaw_deg, float* q)
	{
		float hp = pitch_deg * 0.5f / 57.29578f, hy = yaw_deg * 0.5f / 57.29578f;
		float sx = sinf(hp), cx = cosf(hp), sy = sinf(hy), cy = cosf(hy);
		q[0] = cy * sx; q[1] = sy * cx; q[2] = -sy * sx; q[3] = cy * cx;
	}

	static bool aim_point(const PlayerData& p, float* out)
	{
		const Transform* bone = nullptr;
		if (p.has_skeleton)
			bone = g_aim_bone == 0 ? &p.skeleton.Head : (g_aim_bone == 1 ? &p.skeleton.Neck : &p.skeleton.Spine);
		if (bone && (bone->position[0] != 0.f || bone->position[1] != 0.f || bone->position[2] != 0.f))
		{
			memcpy(out, bone->position, 12);
			return true;
		}
		static const float heights[3] = { 1.62f, 1.5f, 1.25f };
		out[0] = p.x; out[1] = p.y + heights[g_aim_bone < 0 || g_aim_bone > 2 ? 0 : g_aim_bone]; out[2] = p.z;
		return p.is_valid;
	}

	// FOV circle: angular radius projected with the camera's vertical focal scale (|row 1| of the matrix).
	void render_aim_fov(ImDrawList* draw, float screen_w, float screen_h)
	{
		if (!draw || !g_aim_enabled || !g_aim_draw_fov || !g_matrix_valid) return;
		const float* m = g_view_matrix;
		float f = sqrtf(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]);
		float fov = g_aim_fov > 89.f ? 89.f : g_aim_fov;
		float r = tanf(fov / 57.29578f) * f * screen_h * 0.5f;
		ImU32 col = g_aim_target ? IM_COL32(255, 80, 80, 200) : IM_COL32(255, 255, 255, 120);
		draw->AddCircle(ImVec2(screen_w * 0.5f, screen_h * 0.5f), r, col, 64, 1.5f);
	}

	// Mouse-driven aim: the camera follows relative mouse input (BlueStacks shooting mode), so we move the
	// mouse and close the loop on the camera angles read from the view matrix. Pixels-per-degree (and its
	// sign) per axis are learned from how far the camera actually turned for the pixels we sent.
	// Mouse right = yaw up, mouse down = pitch up (Unity: positive pitch looks down). Speed is user-set:
	// the loop is closed through the camera angles every frame, so it only has to be roughly right.
	float g_aim_px_per_deg[2] = { 20.f, 20.f }; // yaw, pitch
	static float s_aim_rem[2] = {};

	static void aim_mouse_move(float dyaw, float dpitch)
	{
		float px[2] = { dyaw * g_aim_px_per_deg[0] + s_aim_rem[0], dpitch * g_aim_px_per_deg[1] + s_aim_rem[1] };
		LONG mv[2];
		for (int k = 0; k < 2; k++)
		{
			px[k] = (std::max)(-250.f, (std::min)(250.f, px[k]));
			mv[k] = (LONG)px[k];
			s_aim_rem[k] = px[k] - (float)mv[k];
		}
		if (!mv[0] && !mv[1]) return;
		INPUT in{};
		in.type = INPUT_MOUSE;
		in.mi.dx = mv[0];
		in.mi.dy = mv[1];
		in.mi.dwFlags = MOUSEEVENTF_MOVE;
		SendInput(1, &in, sizeof(in));
	}

	void update_aimbot(mem::Memory* mem)
	{
		(void)mem;
		g_aim_target = 0;
		const AimProbe& a = g_aim_probe;
		if (!g_aim_enabled || !a.valid || !g_matrix_valid) return;
		float cur_yaw = a.cam_yaw, cur_pitch = a.cam_pitch;
		if (!g_aim_key || !(GetAsyncKeyState(g_aim_key) & 0x8000)) { s_aim_rem[0] = s_aim_rem[1] = 0.f; return; }

		float cam[3];
		if (!camera_pos_from_matrix(g_view_matrix, cam)) return;

		float best = g_aim_fov, best_yaw = 0, best_pitch = 0;
		for (const auto& p : g_players)
		{
			if (!p.is_valid || p.health <= 0) continue;
			float t[3];
			if (!aim_point(p, t)) continue;
			if (g_aim_vis_check && !segment_clear(cam, t)) continue;
			float dx = t[0] - cam[0], dy = t[1] - cam[1], dz = t[2] - cam[2];
			float dist = sqrtf(dx * dx + dy * dy + dz * dz);
			if (dist < 0.5f) continue;
			float yaw = atan2f(dx, dz) * 57.29578f;
			float pitch = -asinf(dy / dist) * 57.29578f;
			float dyaw = wrap180(yaw - cur_yaw), dpitch = pitch - cur_pitch;
			float ang = sqrtf(dyaw * dyaw + dpitch * dpitch);
			if (ang < best) { best = ang; best_yaw = yaw; best_pitch = pitch; g_aim_target = p.base; }
		}
		if (!g_aim_target) return;

		float smooth = g_aim_smooth < 1.f ? 1.f : g_aim_smooth;
		aim_mouse_move(wrap180(best_yaw - cur_yaw) / smooth, (best_pitch - cur_pitch) / smooth);
	}

	bool get_skeleton_bones(mem::Memory* mem, uint64_t player_base, Skeleton& out_skeleton, SkeletonData& out_skeleton_data)
	{
		return get_skeleton_bones_impl(mem, player_base, out_skeleton, out_skeleton_data);
	}

	// =====================================================================
	// 1.0.0: Camera position via PlayerBindings CameraPlaceholder
	// =====================================================================
	bool get_camera_world_position(mem::Memory* mem, uint64_t local_player, float* out_x, float* out_y, float* out_z)
	{
		if (!mem || !mem->IsReady() || !local_player || local_player < 0x10000 || !out_x || !out_y || !out_z)
			return false;
		uint64_t dwc = 0;
		if (!mem->Read(local_player + Offsets::Player_::Transforms, &dwc, sizeof(dwc)) || !dwc) return false;
		uint64_t bindings = 0;
		if (!mem->Read(dwc + Offsets::PlayerTransforms_::Bindings, &bindings, sizeof(bindings)) || !bindings) return false;
		uint64_t cam_placeholder = 0;
		if (!mem->Read(bindings + Offsets::PlayerBindings_::CameraPlaceholder, &cam_placeholder, sizeof(cam_placeholder)) || !cam_placeholder) return false;
		Transform t = get_transform_info(mem, cam_placeholder);
		*out_x = t.position[0]; *out_y = t.position[1]; *out_z = t.position[2];
		return ((std::abs)(t.position[0]) > 0.001f || (std::abs)(t.position[1]) > 0.001f || (std::abs)(t.position[2]) > 0.001f);
	}

	// =====================================================================
	// 1.0.0: Find ClientWorld via heap scan by klass pointer
	// =====================================================================
	static constexpr uint64_t SCAN_START = 0x10000000;
	static constexpr uint64_t SCAN_END   = 0xC0000000;
	static uint64_t s_scan_cursor = SCAN_START;
	static int s_scan_passes = 0;
	static int s_dbg_net_count = -1;
	static int s_dbg_player_objs = 0;
	static int s_dbg_cam_players = 0;
	static int s_world_fails = 0;
	static std::unordered_set<uint64_t> s_dead_worlds;
	static uint32_t s_world_tick = 0;
	static uint64_t s_world_tick_changed_at = 0;
	static uint64_t s_cam_native = 0;
	static uint64_t s_cam_mat_off = 0;
	static uint64_t s_game_camera_klass = 0;
	float g_esp_camera_fov = 60.f;
	static int s_dbg_mat_src = 0;
	static float s_dbg_cam_pos[3] = {};

	static uint64_t get_camera_transform(mem::Memory* mem, uint64_t player)
	{
		if (!s_camera_comp_klass) return 0;
		uint64_t ios = find_part_by_klass(mem, player, s_camera_comp_klass);
		if (!ios) return 0;
		uint64_t cam_trans = 0;
		if (!mem->Read(ios + Offsets::CameraComponent_::CameraTrans, &cam_trans, sizeof(cam_trans)) || cam_trans < 0x10000) return 0;
		return cam_trans;
	}

	// Remote players have no active camera part; the one that does is us.
	static uint64_t detect_local_by_camera(mem::Memory* mem)
	{
		Console::LogInitStage(Console::InitStage::Camera);
		NetObjectList objs = get_net_objects(mem, g_client_world);
		s_dbg_cam_players = 0;
		uint64_t found = 0;
		for (int i = 0; i < objs.count; i++)
		{
			uint64_t obj = 0;
			if (!mem->Read(objs.array + 0x20 + i * 8, &obj, sizeof(obj)) || obj < 0x10000) continue;
			uint64_t k = 0;
			if (!mem->Read(obj, &k, sizeof(k)) || k != s_player_klass) continue;
			if (get_camera_transform(mem, obj))
			{
				s_dbg_cam_players++;
				if (!found) found = obj;
			}
		}
		return found;
	}

	// Live worlds keep advancing their clock (+0x38 seconds) and tick counters; a leftover world freezes all of them.
	static uint32_t world_liveness_hash(mem::Memory* mem, uint64_t world)
	{
		uint32_t v[14] = {};
		mem->Read(world + 0x38, v, sizeof(v));
		return v[0] ^ (v[1] * 31u) ^ (v[10] * 131u) ^ (v[13] * 1031u);
	}

	// Klass-pointer tables also contain the world klass; a live world's registry (gat) points back to it at +0x20.
	static bool is_real_world(mem::Memory* mem, uint64_t world)
	{
		uint64_t registry = 0, back = 0;
		if (!mem->Read(world + Offsets::World_::Registry, &registry, sizeof(registry)) || registry < 0x10000 || (registry & 3)) return false;
		if (!mem->Read(registry + Offsets::Registry_::World, &back, sizeof(back)) || back != world) return false;
		uint64_t storage = 0, sorted = 0;
		if (!mem->Read(registry + Offsets::Registry_::Storage, &storage, sizeof(storage)) || storage < 0x10000 || (storage & 3)) return false;
		if (!mem->Read(storage + Offsets::Storage_::SortedList, &sorted, sizeof(sorted)) || sorted < 0x10000 || (sorted & 3)) return false;
		return true;
	}

	// Incremental: scans a slice of guest memory per call so the overlay never stalls.
	bool find_client_world(mem::Memory* mem, size_t unity_base)
	{
		g_client_world = 0;
		g_local_player = 0;
		g_local_actor_id = 0;
		g_local_team = 0;

		if (!mem || !mem->IsReady())
			return false;

		if (s_scan_cursor == SCAN_START || s_world_klass < 0x10000)
		{
			s_world_klass        = resolve_klass(mem, unity_base, Offsets::TypeInfo::ClientWorld, true);
			s_player_klass       = resolve_klass(mem, unity_base, Offsets::TypeInfo::Player);
			s_grenade_klass      = resolve_klass(mem, unity_base, Offsets::TypeInfo::Grenade);
			s_grenade_col_klass  = resolve_klass(mem, unity_base, Offsets::TypeInfo::GrenadeCollision);
			s_player_model_klass = resolve_klass(mem, unity_base, Offsets::TypeInfo::PlayerModel);
			s_weapon_part_klass  = resolve_klass(mem, unity_base, Offsets::TypeInfo::PlayerWeapon);
			s_camera_comp_klass  = resolve_klass(mem, unity_base, Offsets::TypeInfo::CameraComponent);
			s_game_camera_klass  = resolve_klass(mem, unity_base, Offsets::TypeInfo::GameCamera);
			if (s_world_klass < 0x10000)
				return false;
		}

		constexpr size_t PAGE_SIZE = 4096;
		constexpr uint32_t PAGES_PER_CALL = 2048;
		uint8_t page[PAGE_SIZE];

		uint64_t slice_end = s_scan_cursor + PAGES_PER_CALL * (uint64_t)PAGE_SIZE;
		if (slice_end > SCAN_END || slice_end < s_scan_cursor) slice_end = SCAN_END;
		uint64_t slice_start = s_scan_cursor;
		s_scan_cursor = slice_end;
		if (s_scan_cursor >= SCAN_END)
		{
			s_scan_cursor = SCAN_START;
			s_scan_passes++;
			// Nothing acceptable in a whole pass: the blacklist may hold the live world, so give everything another chance.
			s_dead_worlds.clear();
			Console::Log("[-] find_client_world: pass %d finished, not found (klass 0x%llX)", s_scan_passes, s_world_klass);
		}

		mem->ClearCache();
		for (uint64_t addr = slice_start; addr < slice_end; addr += PAGE_SIZE)
		{
			if (!mem->Read(addr, page, PAGE_SIZE)) continue;
			for (size_t off = 0; off + sizeof(uint64_t) <= PAGE_SIZE; off += 8)
			{
				uint64_t val;
				memcpy(&val, page + off, sizeof(val));
				if (val != s_world_klass) continue;
				uint64_t obj_addr = addr + off;
				uint64_t registry = 0;
				if (!mem->Read(obj_addr + Offsets::World_::Registry, &registry, sizeof(registry)) || registry < 0x10000) continue;
				uint64_t storage = 0;
				if (!mem->Read(registry + Offsets::Registry_::Storage, &storage, sizeof(storage)) || storage < 0x10000) continue;
				if (!is_real_world(mem, obj_addr)) continue;
				if (s_dead_worlds.count(obj_addr)) continue;

				g_client_world = obj_addr;
				s_world_tick = world_liveness_hash(mem, obj_addr);
				s_world_tick_changed_at = GetTickCount64();
				s_scan_cursor = SCAN_START;
				Console::Log("[+] client_world: 0x%llX", obj_addr);

				// Resolve local actor: njh+0x78 → hoj → hbu+0x68 → stn
				uint64_t hoj = 0;
				mem->Read(obj_addr + Offsets::World_::Transport, &hoj, sizeof(hoj));
				if (hoj >= 0x10000)
				{
					// Try hoj as hbu directly, then hoj+0x10 → hbu
					uint64_t local_actor = 0;
					if (mem->Read(hoj + Offsets::Transport_::LocalActor, &local_actor, sizeof(local_actor)) && local_actor >= 0x10000)
					{
						mem->Read(local_actor + Offsets::Actor_::ActorId, &g_local_actor_id, sizeof(g_local_actor_id));
					}
					if (g_local_actor_id == 0)
					{
						uint64_t hbu = 0;
						if (mem->Read(hoj + 0x10, &hbu, sizeof(hbu)) && hbu >= 0x10000)
						{
							if (mem->Read(hbu + Offsets::Transport_::LocalActor, &local_actor, sizeof(local_actor)) && local_actor >= 0x10000)
								mem->Read(local_actor + Offsets::Actor_::ActorId, &g_local_actor_id, sizeof(g_local_actor_id));
						}
					}
				}
				Console::Log("    local_actor_id: %d", g_local_actor_id);

				// Find local player in net object list
				NetObjectList objs = get_net_objects(mem, g_client_world);
				if (objs.array && objs.count > 0)
				{
					for (int i = 0; i < objs.count; i++)
					{
						uint64_t obj = 0;
						if (!mem->Read(objs.array + 0x20 + i * 8, &obj, sizeof(obj)) || obj < 0x10000) continue;
						uint64_t klass = 0;
						if (!mem->Read(obj, &klass, sizeof(klass)) || klass != s_player_klass) continue;
						uint8_t owner_id = 0;
						mem->Read(obj + Offsets::NetObject_::NetId + Offsets::NetObjectId_::OwnerId, &owner_id, sizeof(owner_id));
						if (owner_id == g_local_actor_id)
						{
							g_local_player = obj;
							mem->Read(obj + Offsets::Player_::Team, &g_local_team, sizeof(g_local_team));
							Console::Log("    local_player: 0x%llX (team=%d)", obj, g_local_team);
							break;
						}
					}
				}
				return true;
			}
		}
		return false;
	}

	static bool read_class_name(mem::Memory* mem, uint64_t klass, char* out, size_t out_sz)
	{
		out[0] = 0;
		if (klass < 0x10000 || (klass & 3)) return false;
		// Obfuscated Il2CppClass layout (see dump il2cpp.h): name +0xF4, namespaze +0x88.
		uint64_t name_ptr = 0, ns_ptr = 0;
		if (!mem->Read(klass + Offsets::Klass_::Name, &name_ptr, sizeof(name_ptr)) || name_ptr < 0x10000) return false;
		mem->Read(klass + Offsets::Klass_::Namespace, &ns_ptr, sizeof(ns_ptr));
		char name[64] = {}, ns[64] = {};
		if (!mem->Read(name_ptr, name, sizeof(name) - 1)) return false;
		for (int i = 0; name[i]; i++) if ((unsigned char)name[i] < 0x20 || (unsigned char)name[i] > 0x7E) return false;
		if (!name[0]) return false;
		if (ns_ptr >= 0x10000) mem->Read(ns_ptr, ns, sizeof(ns) - 1);
		for (int i = 0; ns[i]; i++) if ((unsigned char)ns[i] < 0x20 || (unsigned char)ns[i] > 0x7E) { ns[0] = 0; break; }
		snprintf(out, out_sz, "%s%s%s", ns, ns[0] ? "." : "", name);
		return true;
	}

	static bool object_class_name(mem::Memory* mem, uint64_t obj, char* out, size_t out_sz)
	{
		out[0] = 0;
		if (obj < 0x10000 || (obj & 3)) return false;
		uint64_t klass = 0;
		if (!mem->Read(obj, &klass, sizeof(klass))) return false;
		return read_class_name(mem, klass, out, out_sz);
	}

	static void dump_object(mem::Memory* mem, FILE* f, uint64_t obj, uint32_t size, int depth, int max_depth)
	{
		char indent[32] = {};
		for (int i = 0; i < depth * 2 && i < 30; i++) indent[i] = ' ';
		char cls[160];
		object_class_name(mem, obj, cls, sizeof(cls));
		bool is_array = strstr(cls, "[]") != nullptr;
		if (is_array)
		{
			uint64_t len = 0;
			if (!mem->Read(obj + 0x18, &len, sizeof(len))) return;
			fprintf(f, "%s(array len=%llu)\n", indent, len);
			if (len > 24) len = 24;
			for (uint64_t i = 0; i < len; i++)
			{
				uint64_t e = 0;
				mem->Read(obj + 0x20 + i * 8, &e, sizeof(e));
				char ec[160];
				object_class_name(mem, e, ec, sizeof(ec));
				fprintf(f, "%s  [%llu] 0x%016llX %s\n", indent, i, e, ec);
				if (ec[0] && depth < max_depth)
					dump_object(mem, f, e, 0x60, depth + 2, max_depth);
			}
			return;
		}
		uint8_t buf[0x100] = {};
		if (size > sizeof(buf)) size = sizeof(buf);
		if (!mem->Read(obj, buf, size)) { fprintf(f, "%s<unreadable>\n", indent); return; }
		for (uint32_t off = 0x10; off < size; off += 4)
		{
			uint64_t v = 0;
			if (off % 8 == 0 && off + sizeof(v) <= size) memcpy(&v, buf + off, sizeof(v));
			float fv; memcpy(&fv, buf + off, 4);
			int word; memcpy(&word, buf + off, sizeof(word));
			char vc[160] = {};
			bool is_obj = object_class_name(mem, v, vc, sizeof(vc));
			if (is_obj)
				fprintf(f, "%s+0x%02X: 0x%016llX -> %s\n", indent, off, v, vc);
			else
				fprintf(f, "%s+0x%02X: 0x%08X  i=%d f=%g\n", indent, off, (uint32_t)word, word, fv);
			if (is_obj && depth < max_depth && strcmp(vc, "System.String") != 0)
				dump_object(mem, f, v, 0x60, depth + 1, max_depth);
		}
	}

	// One-off calibration: find native Transform / TransformHierarchy offsets that reproduce the
	// player's known world feet position (qdp bounds), walking parents with the candidate layout.
	static void probe_transform_layout(mem::Memory* mem, FILE* f, uint64_t player, uint64_t native)
	{
		uint64_t qdp = 0;
		float c[3] = {}, e[3] = {};
		if (!mem->Read(player + Offsets::Player_::Visibility, &qdp, sizeof(qdp)) || qdp < 0x10000) return;
		mem->Read(qdp + Offsets::Visibility_::Center, c, 12);
		mem->Read(qdp + Offsets::Visibility_::Extents, e, 12);
		float want[3] = { c[0], c[1] - e[1], c[2] };
		fprintf(f, "  probe: expected root world pos (%.2f %.2f %.2f)\n", want[0], want[1], want[2]);

		uint64_t n[0x60 / 8] = {};
		if (!mem->Read(native, n, sizeof(n))) return;
		int hits = 0;
		for (uint32_t offH = 0x08; offH < 0x60 && hits < 20; offH += 8)
		{
			uint64_t H = n[offH / 8];
			if (H < 0x10000 || (H & 7)) continue;
			uint64_t h[0x48 / 8] = {};
			if (!mem->Read(H, h, sizeof(h))) continue;
			for (uint32_t offI = 0x08; offI < 0x60 && hits < 20; offI += 4)
			{
				int I; memcpy(&I, reinterpret_cast<const uint8_t*>(n) + offI, sizeof(I));
				if (I < 0 || I > 4096 || offI == offH) continue;
				for (uint32_t offL = 0; offL < 0x48; offL += 8)
				{
					uint64_t L = h[offL / 8];
					if (L < 0x10000 || (L & 7)) continue;
					for (uint32_t offP = 0; offP < 0x48; offP += 8)
					{
						uint64_t P = h[offP / 8];
						if (P < 0x10000 || (P & 7) || offP == offL) continue;
						int par = 0;
						if (!mem->Read(P + I * 4, &par, sizeof(par)) || par < -1 || par > 4096) continue;
						const int strides[2] = { 48, 40 };
						for (int stride : strides)
						{
							// Walk: world = parent * local, same math as get_transform_info.
							float lp[12];
							if (!mem->Read(L + I * stride, lp, stride == 48 ? 48 : 40)) continue;
							float gx = lp[0], gy = lp[1], gz = lp[2];
							int pi = par, guard = 0;
							bool ok = true;
							while (pi >= 0 && guard++ < 64)
							{
								float t[12];
								if (!mem->Read(L + pi * stride, t, stride == 48 ? 48 : 40)) { ok = false; break; }
								const float* q = stride == 48 ? t + 4 : t + 3;
								const float* s = stride == 48 ? t + 8 : t + 7;
								float sx = gx * s[0], sy = gy * s[1], sz = gz * s[2];
								float x2 = q[0] * 2, y2 = q[1] * 2, z2 = q[2] * 2;
								float xx = q[0] * x2, yy = q[1] * y2, zz = q[2] * z2, xy = q[0] * y2, xz = q[0] * z2, yz = q[1] * z2;
								float wx = q[3] * x2, wy = q[3] * y2, wz = q[3] * z2;
								gx = (1 - (yy + zz)) * sx + (xy - wz) * sy + (xz + wy) * sz + t[0];
								gy = (xy + wz) * sx + (1 - (xx + zz)) * sy + (yz - wx) * sz + t[1];
								gz = (xz - wy) * sx + (yz + wx) * sy + (1 - (xx + yy)) * sz + t[2];
								if (!mem->Read(P + pi * 4, &pi, sizeof(pi))) { ok = false; break; }
							}
							if (!ok || !(std::isfinite)(gx)) continue;
							if (fabsf(gx - want[0]) < 0.6f && fabsf(gz - want[2]) < 0.6f && fabsf(gy - want[1]) < 1.5f)
							{
								fprintf(f, "  HIT: native+0x%X=hierarchy native+0x%X=index(%d) hier+0x%X=localTRS hier+0x%X=parents stride=%d -> (%.2f %.2f %.2f)\n",
									offH, offI, I, offL, offP, stride, gx, gy, gz);
								hits++;
							}
						}
					}
				}
			}
		}
		if (!hits) fprintf(f, "  probe: no layout reproduced the root position\n");
	}

	static void dump_world(mem::Memory* mem)
	{
		FILE* f = nullptr;
		if (fopen_s(&f, "C:\\Users\\Public\\sf2_dump.txt", "w") != 0 || !f) { Console::Log("[-] dump: cannot open file"); return; }
		char n[160];
		auto print_chain = [&](const char* label, uint64_t k) {
			fprintf(f, "%s 0x%llX:", label, k);
			for (int d = 0; d < 6 && k >= 0x10000; d++)
			{
				char cn[160]; read_class_name(mem, k, cn, sizeof(cn));
				uint32_t isz = 0; mem->Read(k + 0xF8, &isz, sizeof(isz));
				fprintf(f, " %s(size 0x%X) <-", cn[0] ? cn : "?", isz);
				uint64_t parent = 0;
				if (!mem->Read(k + Offsets::Klass_::Parent, &parent, sizeof(parent)) || parent == k) break;
				k = parent;
			}
			fprintf(f, "\n");
		};
		print_chain("chain world", s_world_klass);
		print_chain("chain player", s_player_klass);
		print_chain("chain cam", s_camera_comp_klass);
		read_class_name(mem, s_world_klass, n, sizeof(n));       fprintf(f, "world_klass 0x%llX = %s\n", s_world_klass, n);
		read_class_name(mem, s_player_klass, n, sizeof(n));      fprintf(f, "player_klass 0x%llX = %s\n", s_player_klass, n);
		read_class_name(mem, s_camera_comp_klass, n, sizeof(n)); fprintf(f, "cam_klass 0x%llX = %s\n", s_camera_comp_klass, n);
		read_class_name(mem, s_player_model_klass, n, sizeof(n)); fprintf(f, "model_klass 0x%llX = %s\n", s_player_model_klass, n);
		read_class_name(mem, s_weapon_part_klass, n, sizeof(n)); fprintf(f, "weapon_klass 0x%llX = %s\n", s_weapon_part_klass, n);
		read_class_name(mem, s_grenade_klass, n, sizeof(n));     fprintf(f, "grenade_klass 0x%llX = %s\n", s_grenade_klass, n);
		fprintf(f, "local_player 0x%llX\n\n=== world 0x%llX ===\n", g_local_player, g_client_world);
		dump_object(mem, f, g_client_world, 0xA0, 0, 1);
		{
			uint64_t reg = 0, stor = 0, sl = 0;
			mem->Read(g_client_world + Offsets::World_::Registry, &reg, sizeof(reg));
			fprintf(f, "\n=== registry 0x%llX ===\n", reg);
			if (reg) dump_object(mem, f, reg, 0x40, 0, 0);
			if (reg) mem->Read(reg + Offsets::Registry_::Storage, &stor, sizeof(stor));
			fprintf(f, "\n=== storage 0x%llX ===\n", stor);
			if (stor) dump_object(mem, f, stor, 0x40, 0, 0);
			if (stor) mem->Read(stor + Offsets::Storage_::SortedList, &sl, sizeof(sl));
			fprintf(f, "\n=== sorted list 0x%llX ===\n", sl);
			if (sl) dump_object(mem, f, sl, 0x20, 0, 0);
		}

		NetObjectList objs = get_net_objects(mem, g_client_world);
		fprintf(f, "\n=== net objects: %d ===\n", objs.count);
		int dumped = 0;
		for (int i = 0; i < objs.count; i++)
		{
			uint64_t obj = 0;
			mem->Read(objs.array + 0x20 + i * 8, &obj, sizeof(obj));
			object_class_name(mem, obj, n, sizeof(n));
			uint64_t k = 0; mem->Read(obj, &k, sizeof(k));
			fprintf(f, "[%d] 0x%016llX klass=0x%llX %s\n", i, obj, k, n);
		}
		for (int i = 0; i < objs.count && dumped < 4; i++)
		{
			uint64_t obj = 0, k = 0;
			mem->Read(objs.array + 0x20 + i * 8, &obj, sizeof(obj));
			mem->Read(obj, &k, sizeof(k));
			if (k != s_player_klass) continue;
			dumped++;
			fprintf(f, "\n=== player 0x%016llX ===\n", obj);
			dump_object(mem, f, obj, 0xC0, 0, 1);

			{
				uint64_t wmz = 0; mem->Read(obj + Offsets::NetParts_::Container, &wmz, sizeof(wmz));
				for (uint32_t ao = Offsets::NetParts_::PartArrays; ao <= 0x28 && wmz; ao += 8)
				{
					uint64_t parr = 0; mem->Read(wmz + ao, &parr, sizeof(parr));
					fprintf(f, "\n--- wmz+0x%X parts array 0x%llX\n", ao, parr);
					if (parr) dump_object(mem, f, parr, 0, 0, 0);
				}
				uint64_t p40 = 0, k40 = 0;
				uint32_t raw40[16] = {};
				mem->Read(obj + 0x40, &p40, sizeof(p40));
				if (p40) { mem->Read(p40, raw40, sizeof(raw40)); memcpy(&k40, raw40, sizeof(k40)); }
				uint64_t kname = 0; if (k40) mem->Read(k40 + Offsets::Klass_::Name, &kname, sizeof(kname));
				char kn[64] = {}; if (kname) mem->Read(kname, kn, 63);
				fprintf(f, "\n--- ake+0x40 = 0x%llX klass=0x%llX nameptr=0x%llX name='%.20s'\n", p40, k40, kname, kn);
				for (int r = 0; r < 16; r++) fprintf(f, "  +0x%02X: 0x%08X\n", r * 4, raw40[r]);
				uint64_t ios = find_part_by_klass(mem, obj, s_camera_comp_klass);
				fprintf(f, "--- ios part = 0x%llX\n", ios);
				if (ios) dump_object(mem, f, ios, 0x30, 0, 0);
			}
			uint64_t dwc = 0, root = 0, native = 0;
			mem->Read(obj + Offsets::Player_::Transforms, &dwc, sizeof(dwc));
			if (dwc) mem->Read(dwc + Offsets::PlayerTransforms_::RootTransform, &root, sizeof(root));
			if (root) mem->Read(root + Offsets::Camera_::NativePtr, &native, sizeof(native));
			fprintf(f, "\n--- native root transform: dwc=0x%llX root=0x%llX native=0x%llX\n", dwc, root, native);
			if (native)
			{
				uint32_t raw[24] = {};
				mem->Read(native, raw, sizeof(raw));
				for (int r = 0; r < 24; r++) fprintf(f, "  native+0x%02X: 0x%08X\n", r * 4, raw[r]);
				uint64_t hier = 0;
				uint32_t idx = 0;
				if (Offsets::TransformBone_::Matrix <= sizeof(raw) - sizeof(hier))
					memcpy(&hier, reinterpret_cast<const uint8_t*>(raw) + Offsets::TransformBone_::Matrix, sizeof(hier));
				if (Offsets::TransformBone_::Index <= sizeof(raw) - sizeof(idx))
					memcpy(&idx, reinterpret_cast<const uint8_t*>(raw) + Offsets::TransformBone_::Index, sizeof(idx));
				uint32_t hraw[12] = {};
				if (hier) mem->Read(hier, hraw, sizeof(hraw));
				fprintf(f, "  hierarchy 0x%llX idx=%u\n", hier, idx);
				for (int r = 0; r < 12; r++) fprintf(f, "    hier+0x%02X: 0x%08X\n", r * 4, hraw[r]);
				uint64_t list = 0;
				if (Offsets::TransformMatrix_::List <= sizeof(hraw) - sizeof(list))
					memcpy(&list, reinterpret_cast<const uint8_t*>(hraw) + Offsets::TransformMatrix_::List, sizeof(list));
				float trs[12] = {};
				if (list) mem->Read(list + idx * 48, trs, sizeof(trs));
				fprintf(f, "  local TRS: pos(%g %g %g) rot(%g %g %g %g) scale(%g %g %g)\n",
					trs[0], trs[1], trs[2], trs[4], trs[5], trs[6], trs[7], trs[8], trs[9], trs[10]);
				probe_transform_layout(mem, f, obj, native);
			}
			{
				// Native Animator raw dump, to locate m_CullingMode (AlwaysAnimate=0, CullUpdateTransforms=1, CullCompletely=2).
				uint64_t jgi = find_part_named(mem, obj, s_player_model_klass, "jgi");
				uint64_t anim = 0, anim_native = 0;
				if (jgi) mem->Read(jgi + Offsets::PlayerModel_::Animator, &anim, sizeof(anim));
				if (anim >= 0x10000) mem->Read(anim + Offsets::Camera_::NativePtr, &anim_native, sizeof(anim_native));
				fprintf(f, "\n--- animator managed=0x%llX native=0x%llX\n", anim, anim_native);
				if (anim_native >= 0x10000)
				{
					uint32_t raw[0x200 / 4] = {};
					mem->Read(anim_native, raw, sizeof(raw));
					for (int r = 0; r < 0x200 / 4; r++)
						if (raw[r] <= 4) fprintf(f, "  anim+0x%03X: %u\n", r * 4, raw[r]);
				}
			}
		}
		fclose(f);
		Console::Log("[+] dump written to C:\\Users\\Public\\sf2_dump.txt");
	}

	// F10: per-player comparison of animating vs frozen skeletons (qdp culling flags, oyc part, native Animator).
	static void dump_animation_state(mem::Memory* mem)
	{
		FILE* f = nullptr;
		if (fopen_s(&f, "C:\\Users\\Public\\sf2_anim.txt", "w") != 0 || !f) return;
		uint64_t now = GetTickCount64();
		uint64_t oyc_klass = 0;
		for (const auto& p : g_players)
		{
			uint64_t obj = p.base;
			auto it = s_last_good_skeleton.find(obj);
			long long age = (it != s_last_good_skeleton.end() && it->second.sig_init) ? (long long)(now - it->second.sig_changed_at) : -1;
			fprintf(f, "=== player 0x%llX '%s' team=%d pose_unchanged_ms=%lld (%s)\n", obj, p.name.c_str(), p.team, age,
				age < 0 ? "no data" : (age < 300 ? "ANIMATING" : "FROZEN"));

			uint64_t qdp = 0;
			uint8_t q[8] = {};
			if (mem->Read(obj + Offsets::Player_::Visibility, &qdp, sizeof(qdp)) && qdp >= 0x10000) mem->Read(qdp + Offsets::Visibility_::Flags, q, sizeof(q));
			fprintf(f, "  qdp 0x%llX flags +10..+15: oxov=%u odxo=%u nkgh=%u mqpa=%u lwxt=%u ldgm=%u\n", qdp, q[0], q[1], q[2], q[3], q[4], q[5]);

			uint64_t oyc = find_part_named(mem, obj, oyc_klass, "oyc");
			if (oyc)
			{
				uint32_t raw[0x60 / 4] = {};
				mem->Read(oyc, raw, sizeof(raw));
				fprintf(f, "  oyc 0x%llX:", oyc);
				for (int r = 0; r < 0x60 / 4; r++) fprintf(f, "%s%08X", (r % 8) ? " " : "\n    ", raw[r]);
				fprintf(f, "\n");
			}

			uint64_t jgi = find_part_named(mem, obj, s_player_model_klass, "jgi");
			uint64_t anim = 0, native = 0;
			if (jgi) mem->Read(jgi + Offsets::PlayerModel_::Animator, &anim, sizeof(anim));
			if (anim >= 0x10000) mem->Read(anim + Offsets::Camera_::NativePtr, &native, sizeof(native));
			fprintf(f, "  animator managed=0x%llX native=0x%llX", anim, native);
			if (native >= 0x10000)
			{
				uint32_t raw[0x100 / 4] = {};
				mem->Read(native, raw, sizeof(raw));
				for (int r = 0; r < 0x100 / 4; r++) fprintf(f, "%s%08X", (r % 8) ? " " : "\n    ", raw[r]);
			}
			fprintf(f, "\n\n");
		}
		fclose(f);
	}

	static bool s_dump_done_msg = false;
	bool g_esp_debug = false;

	void render_debug(ImDrawList* draw)
	{
		if (!draw) return;
		if ((GetAsyncKeyState(VK_F9) & 1) && g_client_world)
		{
			mem::Memory* m = (mem::Memory*)Drawing::get_memory();
			if (m && m->IsReady()) { m->ClearCache(); dump_world(m); s_dump_done_msg = true; }
		}
		if ((GetAsyncKeyState(VK_F10) & 1) && g_client_world)
		{
			mem::Memory* m = (mem::Memory*)Drawing::get_memory();
			if (m && m->IsReady()) { dump_animation_state(m); s_dump_done_msg = true; }
		}
		if (!g_esp_debug) return;
		if (s_dump_done_msg)
			draw->AddText(ImVec2(10, 120), IM_COL32(0, 200, 255, 255), "dump saved: C:\\Users\\Public\\sf2_dump.txt");
		char buf[768];
		float scan_pct = 100.f * (float)(s_scan_cursor - SCAN_START) / (float)(SCAN_END - SCAN_START);
		snprintf(buf, sizeof(buf),
			"[esp dbg] world_klass=0x%llX player_klass=0x%llX cam_klass=0x%llX\n"
			"world=0x%llX scan=%.0f%% passes=%d\n"
			"local=0x%llX actor=%d team=%d\n"
			"net_objs=%d player_objs=%d drawn=%d matrix=%d src=%d cam_players=%d fov=%.0f (PgUp/PgDn)\n"
			"cam_native=0x%llX mat_off=0x%llX | p0=(%.1f %.1f %.1f)\n"
			"skel stage=%d bones=%d head=(%.1f %.1f %.1f) has_skel=%d skel_on=%d",
			s_world_klass, s_player_klass, s_camera_comp_klass,
			g_client_world, scan_pct, s_scan_passes,
			g_local_player, g_local_actor_id, g_local_team,
			s_dbg_net_count, s_dbg_player_objs, (int)g_players.size(), (int)g_matrix_valid,
			s_dbg_mat_src, s_dbg_cam_players, g_esp_camera_fov,
			s_cam_native, s_cam_mat_off,
			g_players.empty() ? 0.f : g_players[0].x, g_players.empty() ? 0.f : g_players[0].y, g_players.empty() ? 0.f : g_players[0].z,
			s_dbg_skel_stage, s_dbg_skel_count, s_dbg_head[0], s_dbg_head[1], s_dbg_head[2],
			g_players.empty() ? 0 : (int)g_players[0].has_skeleton, (int)g_esp_skeleton);
		draw->AddText(ImVec2(11, 11), IM_COL32(0, 0, 0, 255), buf);
		draw->AddText(ImVec2(10, 10), IM_COL32(0, 255, 0, 255), buf);

		// Visibility research: qdp flags under each player's feet.
		ImVec2 ds = ImGui::GetIO().DisplaySize;
		for (const auto& p : g_players)
		{
			float pos[3] = { p.x, p.y, p.z }, scr[2];
			if (!g_matrix_valid || !world_to_screen(pos, scr, g_view_matrix, ds.x, ds.y)) continue;
			char fl[64];
			snprintf(fl, sizeof(fl), "n%u m%u l%u g%u", p.vis_flags[2], p.vis_flags[3], p.vis_flags[4], p.vis_flags[5]);
			draw->AddText(ImVec2(scr[0] - 20.f + 1.f, scr[1] + 14.f + 1.f), IM_COL32(0, 0, 0, 255), fl);
			draw->AddText(ImVec2(scr[0] - 20.f, scr[1] + 14.f), IM_COL32(255, 255, 0, 255), fl);
		}
	}

	// Il2Cpp TypeInfo slots hold an encoded metadata token until the class is first used in-game.
	static void reresolve_lazy_klasses(mem::Memory* mem, size_t unity_base)
	{
		struct { uint64_t* slot; uintptr_t rva; } k[] = {
			{ &s_player_klass, Offsets::TypeInfo::Player },
			{ &s_grenade_klass, Offsets::TypeInfo::Grenade },
			{ &s_grenade_col_klass, Offsets::TypeInfo::GrenadeCollision },
			{ &s_player_model_klass, Offsets::TypeInfo::PlayerModel },
			{ &s_weapon_part_klass, Offsets::TypeInfo::PlayerWeapon },
			{ &s_camera_comp_klass, Offsets::TypeInfo::CameraComponent },
			{ &s_game_camera_klass, Offsets::TypeInfo::GameCamera },
		};
		for (auto& e : k)
			if (*e.slot < 0x10000 || (*e.slot & 3) || (*e.slot & 0xFFF00000) == 0x20000000)
				*e.slot = resolve_klass(mem, unity_base, e.rva);
	}

	void refresh_client_world(mem::Memory* mem, size_t unity_base)
	{
		if (!mem || !mem->IsReady()) return;
		Console::LogInitStage(Console::InitStage::ClientWorld);
		// Guest pages get remapped physically; a long-lived virt->phys cache returns other pages' data.
		mem->ClearCache();
		{
			static uint64_t s_last = 0;
			uint64_t now = GetTickCount64();
			if (now - s_last > 1000) { s_last = now; reresolve_lazy_klasses(mem, unity_base); }
		}
		if (g_client_world >= 0x10000)
		{
			uint64_t klass = 0;
			if (mem->Read(g_client_world, &klass, sizeof(klass)) && klass == s_world_klass && is_real_world(mem, g_client_world))
			{
				// A world left over from a previous match stays intact in memory; only its network tick stops.
				uint32_t tick = world_liveness_hash(mem, g_client_world);
				uint64_t now = GetTickCount64();
				if (tick != s_world_tick) { s_world_tick = tick; s_world_tick_changed_at = now; }
				else if (now - s_world_tick_changed_at > 5000)
				{
					Console::Log("[-] world 0x%llX tick frozen, rescanning", g_client_world);
					s_dead_worlds.insert(g_client_world);
					g_local_player = 0;
					s_world_fails = 0;
					find_client_world(mem, unity_base);
					return;
				}
				// Still valid, just refresh local player
				NetObjectList objs = get_net_objects(mem, g_client_world);
				g_local_player = 0;
				if (objs.array && objs.count > 0)
				{
					for (int i = 0; i < objs.count; i++)
					{
						uint64_t obj = 0;
						if (!mem->Read(objs.array + 0x20 + i * 8, &obj, sizeof(obj)) || obj < 0x10000) continue;
						uint64_t k = 0;
						if (!mem->Read(obj, &k, sizeof(k)) || k != s_player_klass) continue;
						uint8_t owner_id = 0;
						mem->Read(obj + Offsets::NetObject_::NetId + Offsets::NetObjectId_::OwnerId, &owner_id, sizeof(owner_id));
						if (owner_id == g_local_actor_id) { g_local_player = obj; break; }
					}
				}
				{
					uint64_t by_cam = detect_local_by_camera(mem);
					if (by_cam && (!g_local_player || s_dbg_cam_players == 1)) g_local_player = by_cam;
				}
				if (g_local_player)
					mem->Read(g_local_player + Offsets::Player_::Team, &g_local_team, sizeof(g_local_team));
				s_world_fails = 0;
				return;
			}
			// Tolerate transient read failures; only a world that stays invalid ~1s is dropped.
			if (++s_world_fails < 60) return;
		}
		s_world_fails = 0;
		find_client_world(mem, unity_base);
	}

	// =====================================================================
	static uint64_t s_camera_source_player = 0;

	static bool read_matrix_from_native_camera(mem::Memory* mem, uint64_t native);

	// Try to find Camera from a player's ios (camera component) part
	static bool read_view_matrix_from_player_ios(mem::Memory* mem, uint64_t player_base)
	{
		if (!player_base || !s_camera_comp_klass) return false;
		uint64_t ios = find_part_by_klass(mem, player_base, s_camera_comp_klass);
		if (!ios) return false;
		// ios+0x2C → Camera Transform (managed). Get Camera from the same GameObject.
		uint64_t cam_trans = 0;
		mem->Read(ios + Offsets::CameraComponent_::CameraTrans, &cam_trans, sizeof(cam_trans));
		if (!cam_trans) return false;
		// Navigate: Transform → native → gameObject → components → find Camera
		uint64_t native_obj = 0;
		mem->Read(cam_trans + Offsets::Camera_::NativePtr, &native_obj, sizeof(native_obj));
		if (!native_obj) return false;
		uint64_t game_object = 0;
		mem->Read(native_obj + 0x1C, &game_object, sizeof(game_object));
		if (!game_object) return false;
		uint64_t comp_list = 0;
		mem->Read(game_object + 0x1C, &comp_list, sizeof(comp_list));
		if (!comp_list) return false;
		// Component list: count at +0x0C, first ptr at +0x10
		int comp_count = 0;
		mem->Read(comp_list + 0x0C, &comp_count, sizeof(comp_count));
		if (comp_count <= 0 || comp_count > 32) comp_count = 8;
		for (int c = 0; c < comp_count; c++)
		{
			uint64_t comp_native = 0;
			mem->Read(comp_list + 0x10 + c * 8, &comp_native, sizeof(comp_native));
			if (!comp_native) continue;
			if (read_matrix_from_native_camera(mem, comp_native)) return true;
		}
		return false;
	}

	// Unity camera looks down +Z (left-handed); fills a column-major VP matrix matching world_to_screen.
	static bool build_view_matrix_from_transform(mem::Memory* mem, uint64_t cam_trans)
	{
		Transform t = get_transform_info(mem, cam_trans);
		const float* c = t.position;
		float qx = t.rot[0], qy = t.rot[1], qz = t.rot[2], qw = t.rot[3];
		float qlen = qx * qx + qy * qy + qz * qz + qw * qw;
		if (!(std::isfinite)(qlen) || qlen < 0.9f || qlen > 1.1f) return false;
		if (c[0] == 0.f && c[1] == 0.f && c[2] == 0.f) return false;

		float right[3] = { 1.f - 2.f * (qy * qy + qz * qz), 2.f * (qx * qy + qw * qz), 2.f * (qx * qz - qw * qy) };
		float up[3]    = { 2.f * (qx * qy - qw * qz), 1.f - 2.f * (qx * qx + qz * qz), 2.f * (qy * qz + qw * qx) };
		float fwd[3]   = { 2.f * (qx * qz + qw * qy), 2.f * (qy * qz - qw * qx), 1.f - 2.f * (qx * qx + qy * qy) };

		ImVec2 ds = ImGui::GetIO().DisplaySize;
		float aspect = (ds.y > 1.f) ? ds.x / ds.y : 16.f / 9.f;
		float f = 1.f / tanf(g_esp_camera_fov * 0.5f * 3.14159265f / 180.f);
		float sx = f / aspect, sy = f;

		auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
		float m[16] = {};
		m[0] = sx * right[0]; m[4] = sx * right[1]; m[8]  = sx * right[2]; m[12] = -sx * dot(right, c);
		m[1] = sy * up[0];    m[5] = sy * up[1];    m[9]  = sy * up[2];    m[13] = -sy * dot(up, c);
		m[3] = fwd[0];        m[7] = fwd[1];        m[11] = fwd[2];        m[15] = -dot(fwd, c);
		memcpy(g_view_matrix, m, sizeof(m));
		memcpy(s_dbg_cam_pos, c, sizeof(s_dbg_cam_pos));
		return true;
	}

	// A culled Animator leaves bones frozen in one pose relative to the root; a live one always moves a little.
	static bool pose_is_animating(CachedSkeleton& c, const Skeleton& s, const float* feet)
	{
		const Transform* pick[4] = { &s.Head, &s.LeftHand, &s.RightHand, &s.LeftFoot };
		float sig[12];
		for (int i = 0; i < 4; i++)
			for (int k = 0; k < 3; k++) sig[i * 3 + k] = pick[i]->position[k] - feet[k];
		uint64_t now = GetTickCount64();
		bool changed = !c.sig_init;
		for (int i = 0; i < 12 && !changed; i++) if (fabsf(sig[i] - c.sig[i]) > 1e-4f) changed = true;
		if (changed) { memcpy(c.sig, sig, sizeof(sig)); c.sig_changed_at = now; }
		bool first = !c.sig_init;
		c.sig_init = true;
		if (first) return false;
		return now - c.sig_changed_at < 300;
	}

	static float dist_xz(const float* a, const float* b)
	{
		float dx = a[0] - b[0], dz = a[2] - b[2];
		return sqrtf(dx * dx + dz * dz);
	}

	// A live pose has head above hips, both standing over the player's feet, with human proportions.
	// A pose identical to the cached one while the player moved means the animator stopped updating.
	static bool skeleton_plausible(const Skeleton& s, const float* feet, const Skeleton* prev)
	{
		const float* head = s.Head.position;
		const float* hip = s.Hip.position;
		if ((head[0] == 0.f && head[1] == 0.f && head[2] == 0.f) || (hip[0] == 0.f && hip[1] == 0.f && hip[2] == 0.f)) return false;
		float head_h = head[1] - feet[1], hip_h = hip[1] - feet[1];
		if (head_h < 0.4f || head_h > 2.2f) return false;
		if (hip_h < 0.15f || hip_h > 1.4f) return false;
		if (head[1] - hip[1] < 0.25f) return false;
		if (dist_xz(head, feet) > 1.0f || dist_xz(hip, feet) > 0.8f) return false;
		if (prev)
		{
			float moved = dist_xz(prev->Hip.position, hip);
			if (moved < 1e-4f && dist_xz(hip, feet) > 0.5f) return false;
		}
		return true;
	}

	// Camera origin is where clip x, y and w all vanish: solve rows 0,1,3 of the column-major matrix (Cramer's rule).
	static bool camera_pos_from_matrix(const float* m, float* out)
	{
		float a[3][3] = { { m[0], m[4], m[8] }, { m[1], m[5], m[9] }, { m[3], m[7], m[11] } };
		float b[3] = { -m[12], -m[13], -m[15] };
		auto det3 = [](float x[3][3]) {
			return x[0][0] * (x[1][1] * x[2][2] - x[1][2] * x[2][1])
			     - x[0][1] * (x[1][0] * x[2][2] - x[1][2] * x[2][0])
			     + x[0][2] * (x[1][0] * x[2][1] - x[1][1] * x[2][0]);
		};
		float d = det3(a);
		if (fabsf(d) < 1e-8f) return false;
		for (int c = 0; c < 3; c++)
		{
			float t[3][3];
			memcpy(t, a, sizeof(t));
			for (int r = 0; r < 3; r++) t[r][c] = b[r];
			out[c] = det3(t) / d;
		}
		return true;
	}

	// qdp (ake+0x50): +0x10 bounds center, +0x28 feet position, both world space.
	static bool read_player_feet(mem::Memory* mem, uint64_t player, float* out)
	{
		// Root Transform (dwc+0x14) is always kept current by Unity; qdp bounds are all zeros for some players.
		uint64_t dwc = 0, root = 0;
		if (mem->Read(player + Offsets::Player_::Transforms, &dwc, sizeof(dwc)) && dwc >= 0x10000 &&
			mem->Read(dwc + Offsets::PlayerTransforms_::RootTransform, &root, sizeof(root)) && root >= 0x10000)
		{
			Transform t = get_transform_info(mem, root);
			if ((t.position[0] != 0.f || t.position[1] != 0.f || t.position[2] != 0.f) &&
				(std::isfinite)(t.position[0]) && fabsf(t.position[0]) < 10000.f && fabsf(t.position[2]) < 10000.f)
			{
				out[0] = t.position[0]; out[1] = t.position[1]; out[2] = t.position[2];
				return true;
			}
		}
		uint64_t qdp = 0;
		if (!mem->Read(player + Offsets::Player_::Visibility, &qdp, sizeof(qdp)) || qdp < 0x10000) return false;
		float center[3], ext[3];
		if (!mem->Read(qdp + Offsets::Visibility_::Center, center, sizeof(center))) return false;
		if (!mem->Read(qdp + Offsets::Visibility_::Extents, ext, sizeof(ext))) return false;
		out[0] = center[0]; out[1] = center[1] - ext[1]; out[2] = center[2];
		return (std::isfinite)(out[0]) && (std::isfinite)(out[1]) && (std::isfinite)(out[2]) &&
			(out[0] != 0.f || out[1] != 0.f || out[2] != 0.f) && fabsf(out[0]) < 10000.f && fabsf(out[2]) < 10000.f;
	}

	// Standoff 2 1.2.0 ARM64, dump.cs: поля ygu в системах klb.vjfx.
	// mainCameraController из замыканий Install передаётся в vmc, jfw, iyb и hfq.
	static uintptr_t camera_controller_field(mem::Memory* mem, uint64_t klass)
	{
		static constexpr struct { const char* name; uintptr_t offset; } fields[] = {
			{ "vmc", 0x80 }, // hwmz, dump.cs:1254088
			{ "cwk", 0x50 }, // lmqt, 1255974
			{ "jfw", 0x38 }, // ehxv, 1256163
			{ "afc", 0x50 }, // cryy, 1257195
			{ "iyb", 0xA0 }, // unfw, 1259206
			{ "igy", 0x40 }, // uzjb, 1362846
			{ "awe", 0x30 }, // zvya, 1524130
			{ "hfq", 0x38 }, // xhja, 1524542
			{ "mmu", 0x48 }, // vist, 1526408
			{ "biw", 0x48 }, // pcpy, 1526952
			{ "kkp", 0x48 }, // ilxz, 1727094
			{ "pov", 0x40 }, // qfke, 1742617
			{ "smb", 0x30 }, // bxsc, 1901497
		};
		uint64_t name_ptr = 0;
		char name[4];
		if (!valid_guest_pointer(klass) || !mem->Read(klass + Offsets::Klass_::Name, &name_ptr, sizeof(name_ptr)) ||
			!mem->Read(name_ptr, name, sizeof(name)) || name[3] != 0) return Offsets::Unresolved;
		for (const auto& field : fields)
			if (strcmp(name, field.name) == 0) return field.offset;
		return Offsets::Unresolved;
	}

	static bool looks_like_view_proj(const float* m)
	{
		for (int i = 0; i < 16; ++i)
			if (!std::isfinite(m[i]) || std::abs(m[i]) > 100000.f) return false;
		const float fw = m[3] * m[3] + m[7] * m[7] + m[11] * m[11];
		if (fw < 0.98f || fw > 1.02f) return false;
		float origin[3];
		return camera_pos_from_matrix(m, origin) && valid_transform_position(origin);
	}

	static void multiply_view_projection(const float* projection, const float* view, float* result)
	{
		// Unity хранит матрицы по столбцам. Для W2S нужен projection * worldToCamera.
		for (int col = 0; col < 4; ++col)
			for (int row = 0; row < 4; ++row)
			{
				float value = 0.f;
				for (int k = 0; k < 4; ++k)
					value += projection[k * 4 + row] * view[col * 4 + k];
				result[col * 4 + row] = value;
			}
	}

	static bool read_matrix_from_native_camera(mem::Memory* mem, uint64_t native)
	{
		// libunity.so 1.2.0 ARM64, RVA 0x603BDA4–0x603BE14, 0x60314F0, 0x5997CF4.
		constexpr uintptr_t world_to_camera = 0x70;
		constexpr uintptr_t projection = 0xB0;
		struct CameraMatrices { float view[16], projection[16], cached[16]; };
		static_assert(world_to_camera + offsetof(CameraMatrices, projection) == projection);
		static_assert(world_to_camera + offsetof(CameraMatrices, cached) == Offsets::Camera_::MatrixOffset);

		CameraMatrices matrices;
		if (!valid_guest_pointer(native) || !mem->Read(native + world_to_camera, &matrices, sizeof(matrices))) return false;
		float current[16];
		multiply_view_projection(matrices.projection, matrices.view, current);
		if (!looks_like_view_proj(current)) return false;

		// +0xF0 обновляется при вызове Unity. Неподвижная камера может сохранять одну матрицу много кадров.
		bool fresh = looks_like_view_proj(matrices.cached);
		for (int i = 0; fresh && i < 16; ++i)
		{
			const float tolerance = 1e-5f * std::max(1.f, std::abs(current[i]));
			fresh = std::abs(matrices.cached[i] - current[i]) <= tolerance;
		}
		memcpy(g_view_matrix, fresh ? matrices.cached : current, sizeof(g_view_matrix));
		s_cam_native = native;
		s_cam_mat_off = fresh ? Offsets::Camera_::MatrixOffset : 0;
		return true;
	}

	static bool read_controller_camera(mem::Memory* mem, uint64_t controller)
	{
		if (!valid_guest_pointer(controller)) return false;
		uint64_t klass = 0, camera = 0, camera_klass = 0, native = 0;
		if (!mem->Read(controller, &klass, sizeof(klass)) || !valid_guest_pointer(klass) || !klass_name_is(mem, klass, "mij")) return false;
		if (!mem->Read(controller + Offsets::CameraController_::Camera, &camera, sizeof(camera)) ||
			!valid_guest_pointer(camera) || !mem->Read(camera, &camera_klass, sizeof(camera_klass)) ||
			!valid_guest_pointer(camera_klass) || !klass_name_is(mem, camera_klass, "Camera")) return false;
		if (!mem->Read(camera + Offsets::Camera_::NativePtr, &native, sizeof(native))) return false;
		return read_matrix_from_native_camera(mem, native);
	}

	static bool read_main_camera_controller(mem::Memory* mem, uint64_t player)
	{
		uint64_t systems = 0, array = 0, count = 0;
		if (!valid_guest_pointer(player) || !mem->Read(player + Offsets::NetObject_::Systems, &systems, sizeof(systems)) ||
			!valid_guest_pointer(systems) || !mem->Read(systems + Offsets::NetParts_::PartArrays, &array, sizeof(array)) ||
			!valid_guest_pointer(array) || !mem->Read(array + 0x18, &count, sizeof(count)) || count == 0 || count > 64) return false;
		uint64_t parts[64];
		if (!mem->Read(array + 0x20, parts, count * sizeof(parts[0]))) return false;
		for (size_t i = 0; i < count; ++i)
		{
			uint64_t klass = 0, controller = 0;
			if (!valid_guest_pointer(parts[i]) || !mem->Read(parts[i], &klass, sizeof(klass))) continue;
			const uintptr_t field = camera_controller_field(mem, klass);
			if (field != Offsets::Unresolved && mem->Read(parts[i] + field, &controller, sizeof(controller)) &&
				read_controller_camera(mem, controller)) return true;
		}
		return false;
	}

	static bool scan_game_camera(mem::Memory* mem, size_t unity_base)
	{
		static uint64_t world = 0, controller = 0, cursor = SCAN_START;
		if (world != g_client_world)
		{
			world = g_client_world;
			controller = 0;
			cursor = SCAN_START;
		}
		if (controller && read_controller_camera(mem, controller)) return true;
		controller = 0;
		if (!valid_guest_pointer(s_game_camera_klass) || !klass_name_is(mem, s_game_camera_klass, "mij"))
		{
			s_game_camera_klass = resolve_klass(mem, unity_base, Offsets::TypeInfo::GameCamera);
			if (!valid_guest_pointer(s_game_camera_klass) || !klass_name_is(mem, s_game_camera_klass, "mij")) return false;
		}

		// Ограничиваем поиск одним срезом за кадр, независимо от сканирования ClientWorld.
		constexpr size_t page_size = 4096;
		constexpr size_t pages_per_frame = 1024;
		uint64_t page[page_size / sizeof(uint64_t)];
		const uint64_t end = std::min(SCAN_END, cursor + pages_per_frame * page_size);
		for (; cursor < end; cursor += page_size)
		{
			if (!mem->Read(cursor, page, sizeof(page))) continue;
			for (size_t i = 0; i < page_size / sizeof(uint64_t); ++i)
			{
				if (page[i] != s_game_camera_klass) continue;
				const uint64_t candidate = cursor + i * sizeof(uint64_t);
				if (!read_controller_camera(mem, candidate)) continue;
				controller = candidate;
				return true;
			}
		}
		if (cursor == SCAN_END) cursor = SCAN_START;
		return false;
	}

	static bool find_game_camera(mem::Memory* mem, size_t unity_base)
	{
		if (read_main_camera_controller(mem, g_local_player)) return true;

		// До определения локального игрока ссылка ygu может быть доступна у других cxw.
		const NetObjectList objects = get_net_objects(mem, g_client_world);
		if (!valid_guest_pointer(objects.array)) return scan_game_camera(mem, unity_base);
		for (int i = 0; i < objects.count; ++i)
		{
			uint64_t player = 0, klass = 0;
			if (!mem->Read(objects.array + 0x20 + i * sizeof(player), &player, sizeof(player)) ||
				!valid_guest_pointer(player) || player == g_local_player ||
				!mem->Read(player, &klass, sizeof(klass)) || klass != s_player_klass) continue;
			if (read_main_camera_controller(mem, player)) return true;
		}
		return scan_game_camera(mem, unity_base);
	}

	void update_view_matrix(mem::Memory* mem, size_t unity_base)
	{
		g_matrix_valid = false;
		s_camera_source_player = 0;
		s_dbg_mat_src = 0;
		s_cam_native = 0;
		s_cam_mat_off = 0;
		if (!mem || !mem->IsReady() || !g_client_world) return;

		Console::LogInitStage(Console::InitStage::Camera);
		if (find_game_camera(mem, unity_base))
		{
			g_matrix_valid = true;
			s_camera_source_player = g_local_player;
			s_dbg_mat_src = s_cam_mat_off ? 4 : 5;
			return;
		}

		if (g_local_player >= 0x10000)
		{
			uint64_t cam_trans = get_camera_transform(mem, g_local_player);
			if (cam_trans && build_view_matrix_from_transform(mem, cam_trans))
			{
				g_matrix_valid = true;
				s_camera_source_player = g_local_player;
				s_dbg_mat_src = 2;
				return;
			}
			uint64_t dwc = 0, bindings = 0, placeholder = 0;
			if (mem->Read(g_local_player + Offsets::Player_::Transforms, &dwc, sizeof(dwc)) && dwc &&
				mem->Read(dwc + Offsets::PlayerTransforms_::Bindings, &bindings, sizeof(bindings)) && bindings &&
				mem->Read(bindings + Offsets::PlayerBindings_::CameraPlaceholder, &placeholder, sizeof(placeholder)) && placeholder &&
				build_view_matrix_from_transform(mem, placeholder))
			{
				g_matrix_valid = true;
				s_camera_source_player = g_local_player;
				s_dbg_mat_src = 3;
				return;
			}
		}

		if (g_local_player >= 0x10000 && read_view_matrix_from_player_ios(mem, g_local_player))
		{
			g_matrix_valid = true;
			s_camera_source_player = g_local_player;
			s_dbg_mat_src = 1;
			return;
		}

		// Fallback: try any player with a camera (spectator mode)
		NetObjectList objs = get_net_objects(mem, g_client_world);
		if (!objs.array || objs.count <= 0) return;
		for (int i = 0; i < objs.count; i++)
		{
			uint64_t obj = 0;
			if (!mem->Read(objs.array + 0x20 + i * 8, &obj, sizeof(obj)) || obj < 0x10000) continue;
			uint64_t klass = 0;
			if (!mem->Read(obj, &klass, sizeof(klass)) || klass != s_player_klass) continue;
			if (obj == g_local_player) continue;
			if (read_view_matrix_from_player_ios(mem, obj))
			{
				g_matrix_valid = true;
				s_dbg_mat_src = 1;
				s_camera_source_player = obj;
				return;
			}
		}
	}

	// =====================================================================
	// 1.0.0: Update players from net object registry
	// =====================================================================
	// =====================================================================
	// Visible check: the game's own occlusion geometry (Axlebolt.Obstruction).
	// Culling service vbg holds bnu eihb = boxed wdo with NativeArray<ObstructionBox>;
	// the culler tests camera→target segments against these boxes, we do the same.
	// =====================================================================
	bool g_esp_vis_check = false;
	float g_esp_color_invisible[4] = { 0.55f, 0.55f, 0.55f, 0.85f };
	bool g_aim_vis_check = false;
	int g_vis_box_count = 0;

	struct ObsBox { float c[3], e[3], ax[3][3]; };
	static std::vector<ObsBox> s_obs_boxes;
	static uint64_t s_vbg_klass = 0, s_wdo_klass = 0;
	static uint64_t s_vbg = 0, s_obs_buf = 0, s_obs_world = 0;
	static int s_obs_len = 0;
	static uint64_t s_obs_cursor = SCAN_START;
	static uint64_t s_obs_checked_at = 0;

	static bool read_obstruction_set(mem::Memory* mem, uint64_t vbg, uint64_t* buf, int* len)
	{
		uint64_t k = 0, wdo = 0, wk = 0;
		if (!mem->Read(vbg, &k, sizeof(k)) || k != s_vbg_klass) return false;
		if (!mem->Read(vbg + Offsets::Obstruction_::CullingSet, &wdo, sizeof(wdo)) || wdo < 0x10000 || (wdo & 3)) return false;
		if (!mem->Read(wdo, &wk, sizeof(wk)) || wk < 0x10000) return false;
		if (wk != s_wdo_klass)
		{
			char n[64];
			if (!read_class_name(mem, wk, n, sizeof(n)) || strcmp(n, "wdo") != 0) return false;
			s_wdo_klass = wk;
		}
		uint64_t b = 0; int n = 0;
		if (!mem->Read(wdo + Offsets::Obstruction_::SetBuffer, &b, sizeof(b)) || b < 0x10000) return false;
		if (!mem->Read(wdo + Offsets::Obstruction_::SetLength, &n, sizeof(n)) || n <= 0 || n > 20000) return false;
		*buf = b; *len = n;
		return true;
	}

	static void load_obstruction_boxes(mem::Memory* mem, uint64_t buf, int len)
	{
		using namespace Offsets::Obstruction_;
		std::vector<uint8_t> raw((size_t)len * BoxStride);
		s_obs_boxes.clear();
		for (size_t off = 0; off < raw.size(); off += 4096)
		{
			size_t chunk = (std::min)((size_t)4096, raw.size() - off);
			if (!mem->Read(buf + (uint32_t)off, raw.data() + off, chunk)) return;
		}
		s_obs_boxes.reserve(len);
		for (int i = 0; i < len; i++)
		{
			const uint8_t* r = raw.data() + (size_t)i * BoxStride;
			ObsBox b;
			memcpy(b.c, r + BoxCenter, 12);
			memcpy(b.e, r + BoxExtents, 12);
			memcpy(b.ax, r + BoxRight, 36);
			bool ok = true;
			for (int k = 0; k < 15 && ok; k++) { float v = (&b.c[0])[k]; ok = (std::isfinite)(v) && fabsf(v) < 1e5f; }
			if (ok && b.e[0] >= 0.f && b.e[1] >= 0.f && b.e[2] >= 0.f) s_obs_boxes.push_back(b);
		}
	}

	// vbg is created by the DI container, so its TypeInfo slot can stay an encoded metadata token.
	// Then locate the class by name: the "vbg" string in global-metadata, then the Il2CppClass whose
	// name pointer (+0xF4, obfuscated layout) points at it.
	int g_vis_stage = 0; // 0 TypeInfo, 1 name string, 2 class, 3 instance
	int g_vis_strings = 0, g_vis_passes = 0;
	float g_vis_progress = 0.f;
	static std::vector<uint64_t> s_vbg_name_strs;
	static uint64_t s_name_cursor = SCAN_START;

	static bool find_vbg_klass(mem::Memory* mem, size_t unity_base)
	{
		uint64_t slot = resolve_klass(mem, unity_base, Offsets::Obstruction_::CullingTypeInfo);
		char n[64];
		if (slot >= 0x10000 && read_class_name(mem, slot, n, sizeof(n)) && strcmp(n, "vbg") == 0) { s_vbg_klass = slot; g_vis_stage = 3; return true; }

		constexpr uint32_t PAGES = 1024;
		static uint8_t page[4096 + 8];
		uint64_t end = s_name_cursor + PAGES * 4096u;
		if (end > SCAN_END || end < s_name_cursor) end = SCAN_END;
		if (s_vbg_name_strs.empty())
		{
			g_vis_stage = 1;
			for (uint64_t addr = s_name_cursor; addr < end; addr += 4096)
			{
				if (!mem->Read(addr, page, 4096 + 5)) { if (!mem->Read(addr, page, 4096)) continue; memset(page + 4096, 0xFF, 8); }
				// Decrypted class names may sit in heap blocks, so only require a non-identifier byte before "vbg\0".
				for (uint32_t off = 0; off < 4096; off++)
				{
					uint8_t pre = page[off];
					bool ident = (pre >= 'a' && pre <= 'z') || (pre >= 'A' && pre <= 'Z') || (pre >= '0' && pre <= '9') || pre == '_' || pre == '.';
					if (!ident && page[off + 1] == 'v' && page[off + 2] == 'b' && page[off + 3] == 'g' && page[off + 4] == 0 && s_vbg_name_strs.size() < 4096)
						s_vbg_name_strs.push_back(addr + off + 1);
				}
				g_vis_strings = (int)s_vbg_name_strs.size();
			}
			if (end >= SCAN_END) { s_name_cursor = SCAN_START; g_vis_passes++; } else s_name_cursor = end;
			g_vis_progress = (float)(s_name_cursor - SCAN_START) / (float)(SCAN_END - SCAN_START);
			return false;
		}
		g_vis_stage = 2;
		g_vis_progress = (float)(s_name_cursor - SCAN_START) / (float)(SCAN_END - SCAN_START);
		for (uint64_t addr = s_name_cursor; addr < end; addr += 4096)
		{
			if (!mem->Read(addr, page, 4096)) continue;
			for (uint32_t off = 0; off < 4096; off += 8)
			{
				uint64_t v; memcpy(&v, page + off, sizeof(v));
				if (std::find(s_vbg_name_strs.begin(), s_vbg_name_strs.end(), v) == s_vbg_name_strs.end()) continue;
				uint64_t klass = addr + off - Offsets::Klass_::Name;
				if (read_class_name(mem, klass, n, sizeof(n)) && strcmp(n, "vbg") == 0)
				{
					s_vbg_klass = klass; g_vis_stage = 3;
					Console::Log("[+] obstruction: vbg klass 0x%llX (by name)", klass);
					s_name_cursor = SCAN_START;
					return true;
				}
			}
		}
		if (end >= SCAN_END) { s_name_cursor = SCAN_START; s_vbg_name_strs.clear(); g_vis_passes++; } // nothing matched: rescan strings
		else s_name_cursor = end;
		return false;
	}

	static void update_obstruction(mem::Memory* mem, size_t unity_base)
	{
		if (s_obs_world != g_client_world) { s_obs_world = g_client_world; s_vbg = 0; s_obs_buf = 0; s_obs_boxes.clear(); s_obs_cursor = SCAN_START; }
		g_vis_box_count = (int)s_obs_boxes.size();
		if (!s_vbg_klass && !find_vbg_klass(mem, unity_base)) return;

		uint64_t now = GetTickCount64();
		if (s_vbg)
		{
			if (now - s_obs_checked_at < 1000) return;
			s_obs_checked_at = now;
			uint64_t b = 0; int n = 0;
			if (!read_obstruction_set(mem, s_vbg, &b, &n)) { s_vbg = 0; s_obs_buf = 0; s_obs_boxes.clear(); return; }
			if (b != s_obs_buf || n != s_obs_len) { s_obs_buf = b; s_obs_len = n; load_obstruction_boxes(mem, b, n); }
			g_vis_box_count = (int)s_obs_boxes.size();
			return;
		}

		// Incremental heap scan for a vbg whose set is a live wdo.
		constexpr uint32_t PAGES = 1024;
		uint8_t page[4096];
		uint64_t end = s_obs_cursor + PAGES * 4096u;
		if (end > SCAN_END || end < s_obs_cursor) end = SCAN_END;
		for (uint64_t addr = s_obs_cursor; addr < end; addr += 4096)
		{
			if (!mem->Read(addr, page, sizeof(page))) continue;
			for (uint32_t off = 0; off < 4096; off += 8)
			{
				uint64_t v; memcpy(&v, page + off, sizeof(v));
				if (v != s_vbg_klass) continue;
				uint64_t b = 0; int n = 0;
				if (!read_obstruction_set(mem, addr + off, &b, &n)) continue;
				s_vbg = addr + off; s_obs_buf = b; s_obs_len = n; s_obs_checked_at = now;
				load_obstruction_boxes(mem, b, n);
				g_vis_box_count = (int)s_obs_boxes.size();
				Console::Log("[+] obstruction: vbg 0x%llX, %d boxes", s_vbg, g_vis_box_count);
				s_obs_cursor = SCAN_START;
				return;
			}
		}
		s_obs_cursor = end >= SCAN_END ? SCAN_START : end;
		if (s_obs_cursor == SCAN_START) g_vis_passes++;
		g_vis_progress = (float)(s_obs_cursor - SCAN_START) / (float)(SCAN_END - SCAN_START);
	}

	// Segment a→b against every oriented box (slab test in box space). True = nothing in between.
	static bool segment_clear(const float* a, const float* b)
	{
		if (s_obs_boxes.empty()) return true;
		float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		for (const ObsBox& bx : s_obs_boxes)
		{
			float tmin = 0.f, tmax = 1.f;
			bool hit = true;
			for (int i = 0; i < 3 && hit; i++)
			{
				const float* u = bx.ax[i];
				float o = (a[0] - bx.c[0]) * u[0] + (a[1] - bx.c[1]) * u[1] + (a[2] - bx.c[2]) * u[2];
				float v = d[0] * u[0] + d[1] * u[1] + d[2] * u[2];
				float e = bx.e[i];
				if (fabsf(v) < 1e-6f) { if (o < -e || o > e) hit = false; continue; }
				float t1 = (-e - o) / v, t2 = (e - o) / v;
				if (t1 > t2) std::swap(t1, t2);
				if (t1 > tmin) tmin = t1;
				if (t2 < tmax) tmax = t2;
				if (tmin > tmax) hit = false;
			}
			if (hit) return false;
		}
		return true;
	}

	// Debug: wireframe of obstruction boxes within 25 m of the camera, to check they line up with the walls.
	void render_obstruction_debug(ImDrawList* draw, float screen_w, float screen_h)
	{
		if (!draw || !g_esp_debug || !g_matrix_valid || s_obs_boxes.empty()) return;
		float cam[3];
		if (!camera_pos_from_matrix(g_view_matrix, cam)) return;
		for (const ObsBox& bx : s_obs_boxes)
		{
			float d[3] = { bx.c[0] - cam[0], bx.c[1] - cam[1], bx.c[2] - cam[2] };
			if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 25.f * 25.f) continue;
			float corners[8][3];
			ImVec2 sc[8];
			bool ok = true;
			for (int i = 0; i < 8; i++)
			{
				float s[3] = { (i & 1) ? 1.f : -1.f, (i & 2) ? 1.f : -1.f, (i & 4) ? 1.f : -1.f };
				for (int k = 0; k < 3; k++)
					corners[i][k] = bx.c[k] + bx.ax[0][k] * bx.e[0] * s[0] + bx.ax[1][k] * bx.e[1] * s[1] + bx.ax[2][k] * bx.e[2] * s[2];
				float o[2];
				if (!world_to_screen(corners[i], o, g_view_matrix, screen_w, screen_h)) { ok = false; break; }
				sc[i] = ImVec2(o[0], o[1]);
			}
			if (!ok) continue;
			static const int edges[12][2] = { {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7} };
			for (auto& e : edges) draw->AddLine(sc[e[0]], sc[e[1]], IM_COL32(0, 200, 255, 120), 1.f);
		}
	}

	static bool player_visible(const PlayerData& p, const float* cam)
	{
		if (s_obs_boxes.empty()) return true;
		float pts[3][3];
		int n = 0;
		if (p.has_skeleton)
		{
			const Transform* bones[3] = { &p.skeleton.Head, &p.skeleton.Spine, &p.skeleton.Hip };
			for (auto* t : bones)
				if (t->position[0] != 0.f || t->position[1] != 0.f || t->position[2] != 0.f) memcpy(pts[n++], t->position, 12);
		}
		if (n == 0)
		{
			const float h[3] = { 1.6f, 1.25f, 0.9f };
			for (int i = 0; i < 3; i++) { pts[i][0] = p.x; pts[i][1] = p.y + h[i]; pts[i][2] = p.z; }
			n = 3;
		}
		for (int i = 0; i < n; i++) if (segment_clear(cam, pts[i])) return true;
		return false;
	}

	void update_players(mem::Memory* mem, size_t unity_base)
	{
		g_players.clear();
		if (!mem || !mem->IsReady() || !g_client_world || !s_player_klass) return;
		update_obstruction(mem, unity_base);

		NetObjectList objs = get_net_objects(mem, g_client_world);
		s_dbg_net_count = objs.array ? objs.count : -1;
		s_dbg_player_objs = 0;
		if (!objs.array || objs.count <= 0) return;
		refresh_actor_names(mem);

		// Local player = the one whose eye sits at the camera origin recovered from the view matrix.
		float cam[3];
		const bool cam_ok = g_matrix_valid && camera_pos_from_matrix(g_view_matrix, cam);
		// Local player = the NetObject flagged as ours (mfc.ghwa +0x28; so2 x64 uses the same field at +0x44).
		uint64_t flagged_local = 0;
		for (int i = 0; i < objs.count && !flagged_local; i++)
		{
			uint64_t obj = 0, k = 0;
			uint8_t mine = 0;
			if (!mem->Read(objs.array + 0x20 + i * 8, &obj, sizeof(obj)) || obj < 0x10000) continue;
			if (!mem->Read(obj, &k, sizeof(k)) || k != s_player_klass) continue;
			if (mem->Read(obj + Offsets::NetObject_::IsLocal, &mine, 1) && mine == 1) flagged_local = obj;
		}
		if (flagged_local)
		{
			g_local_player = flagged_local;
			mem->Read(flagged_local + Offsets::Player_::Team, &g_local_team, sizeof(g_local_team));
		}
		else if (cam_ok)
		{
			uint64_t nearest = 0;
			float best_d2 = 3.0f * 3.0f;
			for (int i = 0; i < objs.count; i++)
			{
				uint64_t obj = 0, k = 0;
				if (!mem->Read(objs.array + 0x20 + i * 8, &obj, sizeof(obj)) || obj < 0x10000) continue;
				if (!mem->Read(obj, &k, sizeof(k)) || k != s_player_klass) continue;
				float f[3];
				if (!read_player_feet(mem, obj, f)) continue;
				float dx = f[0] - cam[0], dy = f[1] + 1.5f - cam[1], dz = f[2] - cam[2];
				float d2 = dx * dx + dy * dy + dz * dz;
				if (d2 < best_d2) { best_d2 = d2; nearest = obj; }
			}
			if (nearest)
			{
				g_local_player = nearest;
				mem->Read(nearest + Offsets::Player_::Team, &g_local_team, sizeof(g_local_team));
			}
		}

		g_players.reserve(16);
		for (int i = 0; i < objs.count; i++)
		{
			uint64_t obj = 0;
			if (!mem->Read(objs.array + 0x20 + i * 8, &obj, sizeof(obj)) || obj < 0x10000) continue;
			uint64_t klass = 0;
			if (!mem->Read(obj, &klass, sizeof(klass)) || klass != s_player_klass) continue;
			s_dbg_player_objs++;

			// Skip local player and camera source
			if (obj == g_local_player) continue;
			if (!flagged_local && obj == s_camera_source_player) continue;

			uint8_t team = 0;
			mem->Read(obj + Offsets::Player_::Team, &team, sizeof(team));
			if (team != 0 && team == g_local_team) continue;

			PlayerData p;
			p.base = obj;
			p.team = team;

			// OwnerId (for name lookup)
			uint8_t owner_id = 0;
			mem->Read(obj + Offsets::NetObject_::NetId + Offsets::NetObjectId_::OwnerId, &owner_id, sizeof(owner_id));
			p.actor_id = owner_id;

			{
				float feet[3];
				if (read_player_feet(mem, obj, feet)) { p.x = feet[0]; p.y = feet[1]; p.z = feet[2]; }
			}

			// HP/Armor from ylw (stats part)
			uint64_t ylw = 0;
			if (mem->Read(obj + Offsets::Player_::Stats, &ylw, sizeof(ylw)) && ylw)
			{
				uint16_t stats[6] = {};
				mem->Read(ylw + Offsets::Stats_::Values, stats, sizeof(stats));
				p.health = (int)stats[0];
				p.armor  = (int)stats[3]; // ylw: [0] HP, [2] max, [3] armor (checked against live dumps)
			}

			{
				if (const std::string* nm = find_actor_name(owner_id)) p.name = *nm;
				else { char name_buf[32]; snprintf(name_buf, sizeof(name_buf), "Player_%d", owner_id); p.name = name_buf; }
			}

			{
				uint64_t qdp = 0;
				if (mem->Read(obj + Offsets::Player_::Visibility, &qdp, sizeof(qdp)) && qdp >= 0x10000)
					mem->Read(qdp + Offsets::Visibility_::Flags, p.vis_flags, sizeof(p.vis_flags));
			}
			p.weapon = get_player_weapon(mem, obj, &p.weapon_skin);
			p.is_valid = (p.x != 0.f || p.y != 0.f || p.z != 0.f);

			if (g_esp_skeleton || g_esp_hitbox_outline_fill || g_esp_hitbox_glow)
			{
				// Animator culling stops updating bones of unseen players: draw only a plausible pose,
				// otherwise freeze the last good one, otherwise nothing.
				bool got = get_skeleton_bones(mem, obj, p.skeleton, p.skeleton_data);
				float feet[3] = { p.x, p.y, p.z };
				auto& cached = s_last_good_skeleton[obj];
				bool live = got && skeleton_plausible(p.skeleton, feet, nullptr) && pose_is_animating(cached, p.skeleton, feet);
				if (live)
				{
					cached.skeleton = p.skeleton;
					cached.data = p.skeleton_data;
					memcpy(cached.feet, feet, sizeof(feet));
					cached.valid = true;
					p.has_skeleton = true;
				}
				else if (cached.valid)
				{
					// Replay the last animated pose, carried along with the player's current position.
					float d[3] = { feet[0] - cached.feet[0], feet[1] - cached.feet[1], feet[2] - cached.feet[2] };
					p.skeleton = cached.skeleton;
					p.skeleton_data = cached.data;
					Transform* bones = (Transform*)&p.skeleton;
					for (size_t b = 0; b < sizeof(Skeleton) / sizeof(Transform); b++)
						if (bones[b].position[0] != 0.f || bones[b].position[1] != 0.f || bones[b].position[2] != 0.f)
							for (int k = 0; k < 3; k++) bones[b].position[k] += d[k];
					for (int b = 0; b < ESP_MAX_BONE_COUNT; b++)
						if (p.skeleton_data.valid[b])
							for (int k = 0; k < 3; k++) p.skeleton_data.bones[b][k] += d[k];
					p.has_skeleton = true;
				}
				else
				{
					p.has_skeleton = false;
					p.skeleton_data.has_data = false;
				}
			}

			if (cam_ok) p.visible = player_visible(p, cam);

			s_prev_health[obj] = p.health;
			g_players.push_back(std::move(p));
		}
		for (auto it = s_prev_health.begin(); it != s_prev_health.end(); )
		{
			bool found = false;
			for (const auto& pl : g_players) if (pl.base == it->first) { found = true; break; }
			if (!found) it = s_prev_health.erase(it);
			else ++it;
		}
		for (auto it = s_last_good_skeleton.begin(); it != s_last_good_skeleton.end(); )
		{
			const PlayerData* pl = nullptr;
			for (const auto& q : g_players) if (q.base == it->first) { pl = &q; break; }
			if (!pl || pl->health <= 0) it = s_last_good_skeleton.erase(it);
			else ++it;
		}
	}

	// Corner box: только углы; верхние сегменты — top_color, нижние — bottom_color (как вертикальный градиент у обычного бокса)
	static void draw_corner_box_gradient(ImDrawList* draw_list, const ImVec2& min_p, const ImVec2& max_p, ImU32 top_color, ImU32 bottom_color, float thickness = 1.0f)
	{
		float width = max_p.x - min_p.x;
		float height = max_p.y - min_p.y;
		float corner_length = (width < height ? width : height) * 0.3f;
		if (corner_length < 5.f) corner_length = 5.f;

		draw_list->AddLine(min_p, ImVec2(min_p.x + corner_length, min_p.y), top_color, thickness);
		draw_list->AddLine(min_p, ImVec2(min_p.x, min_p.y + corner_length), top_color, thickness);
		draw_list->AddLine(ImVec2(max_p.x, min_p.y), ImVec2(max_p.x - corner_length, min_p.y), top_color, thickness);
		draw_list->AddLine(ImVec2(max_p.x, min_p.y), ImVec2(max_p.x, min_p.y + corner_length), top_color, thickness);
		draw_list->AddLine(ImVec2(min_p.x, max_p.y), ImVec2(min_p.x + corner_length, max_p.y), bottom_color, thickness);
		draw_list->AddLine(ImVec2(min_p.x, max_p.y), ImVec2(min_p.x, max_p.y - corner_length), bottom_color, thickness);
		draw_list->AddLine(ImVec2(max_p.x, max_p.y), ImVec2(max_p.x - corner_length, max_p.y), bottom_color, thickness);
		draw_list->AddLine(ImVec2(max_p.x, max_p.y), ImVec2(max_p.x, max_p.y - corner_length), bottom_color, thickness);
	}

	static void draw_gradient_box(ImDrawList* draw, const ImVec2& min_p, const ImVec2& max_p, ImU32 top_color, ImU32 bottom_color, ImU32 outline_color)
	{
		if (!draw) return;
		if (max_p.x - min_p.x < 2.f || max_p.y - min_p.y < 2.f) return;

		// Outer/inner black outlines keep old ESP box style.
		draw->AddRect(ImVec2(min_p.x - 1.f, min_p.y - 1.f), ImVec2(max_p.x + 1.f, max_p.y + 1.f), outline_color, 0.f, 0, 1.f);
		draw->AddRect(ImVec2(min_p.x + 1.f, min_p.y + 1.f), ImVec2(max_p.x - 1.f, max_p.y - 1.f), outline_color, 0.f, 0, 1.f);

		// Gradient center frame.
		draw->AddRectFilled(ImVec2(min_p.x, min_p.y), ImVec2(max_p.x, min_p.y + 1.f), top_color);          // top
		draw->AddRectFilled(ImVec2(min_p.x, max_p.y - 1.f), ImVec2(max_p.x, max_p.y), bottom_color);      // bottom
		draw->AddRectFilledMultiColor(ImVec2(min_p.x, min_p.y), ImVec2(min_p.x + 1.f, max_p.y), top_color, top_color, bottom_color, bottom_color); // left
		draw->AddRectFilledMultiColor(ImVec2(max_p.x - 1.f, min_p.y), ImVec2(max_p.x, max_p.y), top_color, top_color, bottom_color, bottom_color); // right
	}

	// Обводка текста 1 пиксель (для HP, флагов, оружия)
	// Мягкая тень как у HK (external DrawTextWithSoftShadow)
	static ImU32 mul_alpha_u32(ImU32 c, float mul)
	{
		ImVec4 f = ImGui::ColorConvertU32ToFloat4(c);
		f.w *= mul;
		if (f.w < 0.f) f.w = 0.f; else if (f.w > 1.f) f.w = 1.f;
		return ImGui::ColorConvertFloat4ToU32(f);
	}

	static void shade_text_vertices_with_gradient(ImDrawList* draw, int vtx_start, int vtx_end, ImVec2 pos, float text_width, ImU32 colL, ImU32 colR, bool anim_left, bool anim_right)
	{
		if (!draw || vtx_end <= vtx_start) return;
		const bool animated = anim_left || anim_right;
		const bool mirror = anim_right && !anim_left;
		ImVec2 p0(pos.x, pos.y);
		ImVec2 p1(pos.x + text_width, pos.y);
		if (animated)
		{
			const float period_sec = 3.2f; // ~3-3.5 sec
			float phase = (float)(ImGui::GetTime() * (6.28318530718 / period_sec));
			if (mirror) phase = -phase;
			const float width_safe = (text_width > 1.f) ? text_width : 1.f;
			const ImVec4 cL = ImGui::ColorConvertU32ToFloat4(colL);
			const ImVec4 cR = ImGui::ColorConvertU32ToFloat4(colR);
			for (int i = vtx_start; i < vtx_end; ++i)
			{
				ImDrawVert& v = draw->VtxBuffer[i];
				float u = (v.pos.x - pos.x) / width_safe; // 0..1
				float t = 0.5f + 0.5f * sinf(u * 3.14159265359f + phase);
				ImVec4 cc;
				cc.x = cL.x + (cR.x - cL.x) * t;
				cc.y = cL.y + (cR.y - cL.y) * t;
				cc.z = cL.z + (cR.z - cL.z) * t;
				cc.w = cL.w + (cR.w - cL.w) * t;
				v.col = ImGui::ColorConvertFloat4ToU32(cc);
			}
			return;
		}
		ImGui::ShadeVertsLinearColorGradientKeepAlpha(draw, vtx_start, vtx_end, p0, p1, colL, colR);
	}

	static void add_text_gradient(ImDrawList* draw, ImFont* font, float font_size, ImVec2 pos, const char* text, ImU32 colL, ImU32 colR, bool anim_left, bool anim_right)
	{
		if (!draw || !font || !text || !text[0]) return;
		int vtx_start = draw->VtxBuffer.Size;
		draw->AddText(font, font_size, pos, colR, text);
		int vtx_end = draw->VtxBuffer.Size;
		if (vtx_end > vtx_start)
		{
			float tw = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, text).x;
			shade_text_vertices_with_gradient(draw, vtx_start, vtx_end, pos, tw, colL, colR, anim_left, anim_right);
		}
	}

	static void draw_text_glow_spot(ImDrawList* draw, ImFont* font, float font_size, ImVec2 pos, const char* text,
		ImU32 colL, ImU32 colR, bool glow_gradient, bool anim_left, bool anim_right)
	{
		if (!draw || !font || !text || !text[0]) return;
		const bool animated = anim_left || anim_right;
		const float pulse = animated ? (0.88f + 0.12f * sinf((float)ImGui::GetTime() * (6.28318530718f / 3.5f))) : 1.0f;
		const int   rings = 8;
		const float max_d = (std::max)(4.2f, font_size * 0.48f);
		float time_phase = animated ? (float)ImGui::GetTime() * 0.95f : 0.0f;
		if (animated && anim_right && !anim_left) time_phase = -time_phase;
		for (int ring = rings; ring >= 1; --ring)
		{
			float t = (float)ring / (float)rings;
			float d = max_d * t;
			float falloff = std::exp(-t * t * 2.2f);
			float a_mul = 0.15f * falloff * pulse;
			ImU32 gL = mul_alpha_u32(colL, a_mul);
			ImU32 gR = mul_alpha_u32(colR, a_mul);
			int samples = 16 + ring * 8;
			float phase = time_phase + (float)ring * 0.57f;
			for (int s = 0; s < samples; ++s)
			{
				float a = phase + (6.28318530718f * (float)s) / (float)samples;
				float ox = cosf(a) * d;
				float oy = sinf(a) * d * 0.95f;
				ImVec2 gp(pos.x + ox, pos.y + oy);
				if (glow_gradient)
					add_text_gradient(draw, font, font_size, gp, text, gL, gR, anim_left, anim_right);
				else
					draw->AddText(font, font_size, gp, gR, text);
			}
		}
		// Central soft spot to keep the glow "filled" like HP/Armor bar glow.
		ImU32 cL = mul_alpha_u32(colL, 0.11f * pulse);
		ImU32 cR = mul_alpha_u32(colR, 0.11f * pulse);
		if (glow_gradient)
			add_text_gradient(draw, font, font_size, ImVec2(floorf(pos.x), floorf(pos.y)), text, cL, cR, anim_left, anim_right);
		else
			draw->AddText(font, font_size, ImVec2(floorf(pos.x), floorf(pos.y)), cR, text);
	}

	static void draw_text_soft_shadow(ImDrawList* draw, ImFont* font, float font_size, ImVec2 pos, ImU32 text_col, const char* text,
		bool glow = false, bool glow_gradient = false, ImU32 glow_alt_col = 0)
	{
		float ta = ImGui::ColorConvertU32ToFloat4(text_col).w;
		if (ta < 0.003f) return;
		if (glow)
		{
			ImU32 glow_col = glow_alt_col ? glow_alt_col : text_col;
			draw_text_glow_spot(draw, font, font_size, pos, text, glow_col, text_col, glow_gradient, false, false);
		}
		int sh1a = (std::max)(0, (std::min)(255, (int)(140.f * ta)));
		int sh2a = (std::max)(0, (std::min)(255, (int)(55.f * ta)));
		ImU32 sh1 = IM_COL32(0, 0, 0, sh1a);
		ImU32 sh2 = IM_COL32(0, 0, 0, sh2a);
		draw->AddText(font, font_size, ImVec2(floorf(pos.x + 1.5f), floorf(pos.y + 1.5f)), sh1, text);
		draw->AddText(font, font_size, ImVec2(floorf(pos.x + 2.5f), floorf(pos.y + 2.5f)), sh2, text);
		draw->AddText(font, font_size, ImVec2(floorf(pos.x), floorf(pos.y)), text_col, text);
	}

	void draw_soft_shadow_text(ImDrawList* draw, ImFont* font, float font_size, ImVec2 pos, ImU32 text_col, const char* text)
	{
		draw_text_soft_shadow(draw, font, font_size, pos, text_col, text);
	}

	// Тот же soft shadow, но с градиентом слева-направо по основному тексту (тень не трогаем).
	// Left / Right animated: перелив градиента; Right — фаза в обратную сторону.
	static void draw_text_soft_shadow_gradient(ImDrawList* draw, ImFont* font, float font_size, ImVec2 pos, ImU32 colL, ImU32 colR, const char* text,
		bool anim_left, bool anim_right, bool glow = false, bool glow_gradient = false)
	{
		const bool animated = anim_left || anim_right;
		float ta = (std::min)(ImGui::ColorConvertU32ToFloat4(colL).w, ImGui::ColorConvertU32ToFloat4(colR).w);
		if (ta < 0.003f) return;
		if (glow)
		{
			draw_text_glow_spot(draw, font, font_size, pos, text, colL, colR, glow_gradient, anim_left, anim_right);
		}
		int sh1a = (std::max)(0, (std::min)(255, (int)(140.f * ta)));
		int sh2a = (std::max)(0, (std::min)(255, (int)(55.f * ta)));
		ImU32 sh1 = IM_COL32(0, 0, 0, sh1a);
		ImU32 sh2 = IM_COL32(0, 0, 0, sh2a);
		// Тень
		draw->AddText(font, font_size, ImVec2(floorf(pos.x + 1.5f), floorf(pos.y + 1.5f)), sh1, text);
		draw->AddText(font, font_size, ImVec2(floorf(pos.x + 2.5f), floorf(pos.y + 2.5f)), sh2, text);
		// Основной текст одним цветом, затем перекрашиваем в градиент
		int vtx_start = draw->VtxBuffer.Size;
		draw->AddText(font, font_size, ImVec2(floorf(pos.x), floorf(pos.y)), colR, text);
		int vtx_end = draw->VtxBuffer.Size;
		if (vtx_end > vtx_start) {
			float tw = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, text).x;
			ImVec2 p0(pos.x, pos.y);
			ImVec2 p1(pos.x + tw, pos.y);
			shade_text_vertices_with_gradient(draw, vtx_start, vtx_end, p0, tw, colL, colR, anim_left, anim_right);
		}
	}

	// Вариант без тени (для Kill Animated, чтобы не оставалась чёрная "маска")
	static void draw_text_plain(ImDrawList* draw, ImFont* font, float font_size, ImVec2 pos, ImU32 col, const char* text)
	{
		draw->AddText(font, font_size, ImVec2(floorf(pos.x), floorf(pos.y)), col, text);
	}

	static void draw_text_plain_gradient(ImDrawList* draw, ImFont* font, float font_size, ImVec2 pos, ImU32 colL, ImU32 colR, const char* text)
	{
		int vtx_start = draw->VtxBuffer.Size;
		draw->AddText(font, font_size, ImVec2(floorf(pos.x), floorf(pos.y)), colR, text);
		int vtx_end = draw->VtxBuffer.Size;
		if (vtx_end > vtx_start) {
			ImVec2 p0(pos.x, pos.y);
			ImVec2 p1 = ImVec2(pos.x + font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, text).x, pos.y);
			ImGui::ShadeVertsLinearColorGradientKeepAlpha(draw, vtx_start, vtx_end, p0, p1, colL, colR);
		}
	}

	static void draw_text_outline_1px(ImDrawList* draw, ImFont* font, float font_size, ImVec2 pos, ImU32 text_col, ImU32 outline_col, const char* text)
	{
		const ImU32 o = outline_col;
		for (int dx = -1; dx <= 1; dx++)
			for (int dy = -1; dy <= 1; dy++)
				if (dx != 0 || dy != 0)
					draw->AddText(font, font_size, ImVec2(floorf(pos.x + dx), floorf(pos.y + dy)), o, text);
		draw->AddText(font, font_size, ImVec2(floorf(pos.x), floorf(pos.y)), text_col, text);
	}

	static ImU32 lerp_color(ImU32 low, ImU32 high, float t)
	{
		t = (t < 0.f) ? 0.f : (t > 1.f) ? 1.f : t;
		int r1 = (int)(low >> 0) & 0xFF, g1 = (int)(low >> 8) & 0xFF, b1 = (int)(low >> 16) & 0xFF, a1 = (int)(low >> 24) & 0xFF;
		int r2 = (int)(high >> 0) & 0xFF, g2 = (int)(high >> 8) & 0xFF, b2 = (int)(high >> 16) & 0xFF, a2 = (int)(high >> 24) & 0xFF;
		int r = (int)(r1 + (r2 - r1) * t);
		int g = (int)(g1 + (g2 - g1) * t);
		int b = (int)(b1 + (b2 - b1) * t);
		int a = (int)(a1 + (a2 - a1) * t);
		return IM_COL32(r, g, b, a);
	}

	static void make_animated_gradient_colors(const float base_top[4], const float base_bottom[4], bool anim_left, bool anim_right, float out_top[4], float out_bottom[4])
	{
		const bool animated = anim_left || anim_right;
		if (!animated)
		{
			for (int i = 0; i < 4; ++i) { out_top[i] = base_top[i]; out_bottom[i] = base_bottom[i]; }
			return;
		}
		const float period_sec = 3.5f;
		float tcoef = (float)ImGui::GetTime() * (6.28318530718f / period_sec);
		if (anim_right && !anim_left) tcoef = -tcoef;
		const float wave = 0.5f + 0.5f * sinf(tcoef);
		for (int i = 0; i < 4; ++i)
		{
			out_top[i] = base_top[i] + (base_bottom[i] - base_top[i]) * wave;
			out_bottom[i] = base_bottom[i] + (base_top[i] - base_bottom[i]) * wave;
		}
	}

	static void draw_soul_particles(ImDrawList* draw, const float* matrix, float screen_w, float screen_h,
		const PlayerData& p, float /*kill_alpha*/, float elapsed, uint32_t soul_salt)
	{
		if (!draw || !g_soul_animation) return;
		float delay = g_soul_appear_delay_sec;
		if (delay < 0.f) delay = 0.f;
		float life = (g_soul_lifetime_sec > 0.01f) ? g_soul_lifetime_sec : 0.01f;
		float fo = soul_fade_tail_sec();
		float env = soul_alpha_envelope_timeline(elapsed, delay, k_soul_fade_in_sec, life, fo);
		float soul_a = env;
		if (soul_a <= 0.01f) return;

		float st[4], sb[4];
		if (g_soul_gradient)
			make_animated_gradient_colors(g_soul_color_top, g_soul_color_bottom, g_soul_gradient_anim_left, g_soul_gradient_anim_right, st, sb);
		else {
			for (int i = 0; i < 4; ++i) { st[i] = g_soul_color_top[i]; sb[i] = g_soul_color_top[i]; }
		}
		float y_min = p.y;
		float y_max = p.y + 1.8f;
		float inv_y = (y_max > y_min) ? (1.f / (y_max - y_min)) : 0.f;

		auto grad_rgba = [y_min, inv_y, st, sb, soul_a](float wy, float a_scale) {
			float t = (wy - y_min) * inv_y;
			if (t < 0.f) t = 0.f; else if (t > 1.f) t = 1.f;
			float r = st[0] + (sb[0] - st[0]) * t;
			float g = st[1] + (sb[1] - st[1]) * t;
			float b = st[2] + (sb[2] - st[2]) * t;
			float a = (st[3] + (sb[3] - st[3]) * t) * a_scale * soul_a;
			return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a));
		};

		PlayerData p_draw = p;
		if (p_draw.has_skeleton && p_draw.skeleton_data.has_data)
			skeleton_correct_by_hip(p_draw);
		HitboxData hitboxes{};
		bool has_hb_data = (p_draw.has_skeleton && p_draw.skeleton_data.has_data);
		if (has_hb_data) {
			hitboxes = get_real_hitboxes(p_draw.skeleton_data);
			has_hb_data = hitboxes.has_data;
		}

		// Бюджет частиц только от скелета/хитбоксов — не от площади на экране (иначе при подходе камеры
		// растёт projected area и каждый кадр добавляются новые частицы).
		int budget = 320;
		float sum_vol = 0.f;
		if (has_hb_data) {
			int hb_count = 0;
			for (int hi = 0; hi < hitboxes.count; ++hi) {
				if (!hitboxes.hitboxes[hi].valid) continue;
				++hb_count;
				sum_vol += soul_hitbox_volume_approx(hitboxes.hitboxes[hi]);
			}
			if (hb_count == 0) {
				has_hb_data = false;
			} else {
				if (sum_vol < 1e-6f) sum_vol = 1.f;
				budget = (int)(380.f + sum_vol * 0.022f + (float)hb_count * 14.f);
				budget = (std::max)(budget, 460);
				budget = (std::min)(budget, 840);
			}
		}
		if (sum_vol < 1e-6f) sum_vol = 1.f;

		// Классический красивый пресет glow.
		const float glow_compact = 1.f;
		const float g0b = 1.85f + 2.85f * glow_compact;
		const float g1b = 1.05f + 1.35f * glow_compact;
		const float g2b = 0.48f + 0.72f * glow_compact;
		const float a0b = 0.028f + 0.022f * glow_compact;
		const float a1b = 0.065f + 0.038f * glow_compact;
		const float a2b = 0.18f + 0.075f * glow_compact;
		const float soul_px_core = 1.05f;
		const float soul_core_a = 0.86f;
		float t_anim = (float)ImGui::GetTime();
		auto emit_particle = [&, g0b, g1b, g2b, a0b, a1b, a2b, soul_core_a](const Vec3& w, uint32_t ph_seed) {
			float ph = (float)(ph_seed % 20000u) * 0.00032f;
			float wbx = sinf(t_anim * 2.35f + ph) * 0.026f + sinf(t_anim * 1.55f + ph * 1.73f) * 0.015f;
			float wby = cosf(t_anim * 1.92f + ph * 1.15f) * 0.021f + sinf(t_anim * 2.72f + ph * 0.9f) * 0.013f;
			float wbz = sinf(t_anim * 1.68f + ph * 0.82f) * 0.025f + cosf(t_anim * 2.05f + ph * 1.38f) * 0.016f;
			Vec3 wp = vec3(w.x + wbx, w.y + wby, w.z + wbz);
			ImVec2 scr;
			if (!world_to_screen_vec3(matrix, screen_w, screen_h, wp, scr)) return;
			const float c = soul_px_core;
			draw->AddCircleFilled(scr, c + g0b, grad_rgba(wp.y, a0b), 16);
			draw->AddCircleFilled(scr, c + g1b, grad_rgba(wp.y, a1b), 16);
			draw->AddCircleFilled(scr, c + g2b, grad_rgba(wp.y, a2b), 14);
			draw->AddCircleFilled(scr, c, grad_rgba(wp.y, soul_core_a), 14);
		};

		if (has_hb_data) {
			float rem_vol = sum_vol;
			int left = budget;
			for (int hi = 0; hi < hitboxes.count; ++hi) {
				const Hitbox& hb = hitboxes.hitboxes[hi];
				if (!hb.valid) continue;
				float v = soul_hitbox_volume_approx(hb);
				int alloc = (rem_vol > 1e-5f) ? (int)((float)left * (v / rem_vol) + 0.5f) : left;
				const int min_hb = 8;
				alloc = (std::max)(alloc, min_hb);
				alloc = (std::min)(alloc, left);
				left -= alloc;
				rem_vol -= v;
				if (alloc <= 0) continue;
				uint32_t hbase = soul_mix32(soul_salt, (uint32_t)hi * 1315423911u);
				const int n_strat = alloc;
				int sent = 0;
				if (hb.type == 0) {
					int nx = (int)ceilf(powf((float)(std::max)(n_strat, 1), 1.f / 3.f));
					nx = (std::max)(nx, 3);
					int ny = nx;
					int nz = (std::max)(3, (n_strat + nx * ny - 1) / (nx * ny));
					for (int iz = 0; iz < nz && sent < n_strat; ++iz)
						for (int iy = 0; iy < ny && sent < n_strat; ++iy)
							for (int ix = 0; ix < nx && sent < n_strat; ++ix) {
								Vec3 w;
								soul_strat_sample_obb(hb, p_draw.skeleton_data, soul_mix32(hbase, (uint32_t)sent), ix, iy, iz, nx, ny, nz, w);
								emit_particle(w, soul_mix32(hbase, (uint32_t)sent));
								++sent;
							}
				} else {
					int n_rings = (int)ceilf(sqrtf((float)(std::max)(n_strat, 24) / 6.f));
					n_rings = (std::max)(n_rings, 5);
					int n_disk = (std::max)(5, (n_strat + n_rings - 1) / n_rings);
					for (int r = 0; r < n_rings && sent < n_strat; ++r)
						for (int k = 0; k < n_disk && sent < n_strat; ++k) {
							Vec3 w;
							soul_strat_sample_capsule(hb, p_draw.skeleton_data, soul_mix32(hbase, (uint32_t)sent), r, n_rings, k, n_disk, w);
							emit_particle(w, soul_mix32(hbase, (uint32_t)sent));
							++sent;
						}
				}
			}
		} else {
			int nx = 7, ny = 10, nz = 6;
			int sent = 0;
			for (int iz = 0; iz < nz && sent < budget; ++iz)
				for (int iy = 0; iy < ny && sent < budget; ++iy)
					for (int ix = 0; ix < nx && sent < budget; ++ix) {
						float jx = (soul_u01(soul_salt, ix, iy) - 0.5f) * 0.9f;
						float jy = (soul_u01(soul_salt, iy, iz) - 0.5f) * 0.9f;
						float jz = (soul_u01(soul_salt, iz, ix) - 0.5f) * 0.9f;
						float fx = (((float)ix + 0.5f + jx / (float)nx) / (float)nx) * 2.f - 1.f;
						float fy = (((float)iy + 0.5f + jy / (float)ny) / (float)ny);
						float fz = (((float)iz + 0.5f + jz / (float)nz) / (float)nz) * 2.f - 1.f;
						Vec3 w = vec3(p_draw.x + fx * 0.35f, p_draw.y + fy * 1.75f, p_draw.z + fz * 0.35f);
						emit_particle(w, soul_mix32(soul_salt, (uint32_t)sent + 50000u));
						++sent;
					}
		}
	}

	static ImU32 color_with_alpha(ImU32 col, int alpha)
	{
		return (col & 0x00FFFFFF) | ((alpha & 0xFF) << 24);
	}

	void render(ImDrawList* draw, float screen_w, float screen_h)
	{
		s_glow_triangles.clear();
		s_kill_fade_glow_batches.clear();
		if (!draw)
			return;
		if (!g_esp_enabled)
			return;
		if (!g_matrix_valid)
			return;
		const ImU32 outline_color = IM_COL32(0, 0, 0, 255);
		float box_top_f[4], box_bot_f[4];
		make_animated_gradient_colors(g_esp_color_box, g_esp_color_box_grad, g_esp_box_gradient_anim_left, g_esp_box_gradient_anim_right, box_top_f, box_bot_f);
		ImU32 box_color_top = ImGui::ColorConvertFloat4ToU32(ImVec4(box_top_f[0], box_top_f[1], box_top_f[2], box_top_f[3]));
		ImU32 box_color_bottom = ImGui::ColorConvertFloat4ToU32(ImVec4(box_bot_f[0], box_bot_f[1], box_bot_f[2], box_bot_f[3]));
		// Удалить анимацию для игроков, которых больше нет в списке
		for (auto it = s_display_hp.begin(); it != s_display_hp.end(); ) {
			bool found = false;
			for (const auto& pl : g_players) if (pl.base == it->first) { found = true; break; }
			if (!found) it = s_display_hp.erase(it); else ++it;
		}
		for (auto it = s_display_armor.begin(); it != s_display_armor.end(); ) {
			bool found = false;
			for (const auto& pl : g_players) if (pl.base == it->first) { found = true; break; }
			if (!found) it = s_display_armor.erase(it); else ++it;
		}
		if (!g_esp_smooth_elements) {
			g_smooth_elements_state.clear();
		}
		else {
			for (auto it = g_smooth_elements_state.begin(); it != g_smooth_elements_state.end(); ) {
				bool found = false;
				for (const auto& pl : g_players) {
					std::string pid = pl.name + "_" + std::to_string(pl.base);
					ImGuiID id = (ImGuiID)(std::hash<std::string>{}(pid) & 0xFFFFFFFFu);
					if (id == it->first) { found = true; break; }
				}
				if (!found) it = g_smooth_elements_state.erase(it);
				else ++it;
			}
		}
		double now_sec = ImGui::GetTime();
		if (!g_kill_animated) {
			g_kill_fade_entries.clear();
			g_last_alive.clear();
			g_prev_hp.clear();
		}
		ImVec2 crosshair(screen_w * 0.5f, screen_h * 0.5f);
		float dt = ImGui::GetIO().DeltaTime;
		std::unordered_set<ImGuiID> refreshed_alive_ids;

		// Удалить "старые" выстрелы старше 1с, чтобы не привязывать килл к древнему шоту
		{
			double now_capture = now_sec;
			g_pending_shots.erase(
				std::remove_if(g_pending_shots.begin(), g_pending_shots.end(),
					[now_capture](const PendingShot& s) {
						return (now_capture - s.time_sec) > PENDING_SHOT_MAX_AGE_SEC;
					}),
				g_pending_shots.end());
		}

		if (!g_esp_switching) {
			g_weapon_switch_anim.clear();
			g_switch_prev_weapon.clear();
		} else {
			for (auto it = g_weapon_switch_anim.begin(); it != g_weapon_switch_anim.end(); ) {
				if (now_sec >= it->second.start_sec + (double)it->second.duration_sec)
					it = g_weapon_switch_anim.erase(it);
				else
					++it;
			}
		}

		for (const auto& p : g_players)
		{
			std::string pid = p.name + "_" + std::to_string(p.base);
			ImGuiID id = (ImGuiID)(std::hash<std::string>{}(pid) & 0xFFFFFFFFu);

			int curr_hp = (p.health < 0) ? 0 : (p.health > 1000) ? 1000 : p.health;
			int prev_hp = 0;
			auto it_prev = g_prev_hp.find(id);
			if (it_prev != g_prev_hp.end())
				prev_hp = it_prev->second;
			float player_alpha = 1.0f;
			SmoothElementsState* smooth_state = nullptr;
			if (g_esp_smooth_elements) {
				auto& st = g_smooth_elements_state[id];
				if (!st.initialized) {
					st.initialized = true;
					st.first_seen_time = now_sec;
					st.weapon_prev = p.weapon;
					st.weapon_curr = p.weapon;
					st.weapon_blend = 1.0f;
				}
				else {
					if (p.weapon != st.weapon_curr) {
						st.weapon_prev = st.weapon_curr;
						st.weapon_curr = p.weapon;
						st.weapon_blend = 0.0f;
					}
					if (st.weapon_blend < 1.0f && dt > 0.0f) {
						st.weapon_blend += dt / SMOOTH_WEAPON_SWAP_DURATION_SEC;
						if (st.weapon_blend > 1.0f) st.weapon_blend = 1.0f;
					}
				}
				float seen_elapsed = (float)(now_sec - st.first_seen_time);
				if (seen_elapsed < 0.f) seen_elapsed = 0.f;
				player_alpha = (std::min)(1.0f, seen_elapsed / SMOOTH_APPEAR_DURATION_SEC);
				smooth_state = &st;
			}
			const bool hidden = g_esp_vis_check && !p.visible;
			const ImU32 invis_col = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_invisible[0], g_esp_color_invisible[1], g_esp_color_invisible[2], g_esp_color_invisible[3]));
			const ImU32 vis_box_top = hidden ? invis_col : box_color_top;
			const ImU32 vis_box_bot = hidden ? invis_col : box_color_bottom;

			if (g_esp_switching && p.base) {
				bool alive_for_sw = p.is_valid && !(p.x == 0.f && p.y == 0.f && p.z == 0.f) && curr_hp > 0 && p.health <= 1000;
				if (alive_for_sw && !p.weapon.empty()) {
					auto& prev = g_switch_prev_weapon[p.base];
					if (!prev.empty() && prev != p.weapon) {
						float dur = weapon_switch_duration_sec_from_name(p.weapon);
						if (dur > 0.001f)
							g_weapon_switch_anim[p.base] = { now_sec, dur };
					}
					prev = p.weapon;
				} else {
					g_switch_prev_weapon.erase(p.base);
					g_weapon_switch_anim.erase(p.base);
				}
			}

			if (!p.is_valid || (p.x == 0.f && p.y == 0.f && p.z == 0.f) || curr_hp <= 0 || p.health > 1000)
			{
				// Настоящий килл: здоровье перешло из >0 в <=0 для этого ID.
				if (prev_hp > 0 && curr_hp <= 0) {
					// Ищем последний выстрел по этому игроку (для KillAnimated + BulletTracer)
					auto last_it = g_pending_shots.end();
					for (auto it = g_pending_shots.begin(); it != g_pending_shots.end(); ++it)
						if (it->player_base == p.base) last_it = it;

					// Kill Animated: запускается только по факту смерти (HP <= 0),
					// а не по событию выстрела. Берём последний живой снапшот игрока.
					const bool kill_fade_req = (g_kill_animated && g_kill_fade_duration_sec > 0.01f);
					const bool soul_fade_req = (g_soul_animation && soul_timeline_total_sec() > 0.01f);
					if ((kill_fade_req || soul_fade_req)) {
						auto it_snap = g_last_alive.find(id);
						if (it_snap != g_last_alive.end()) {
							KillFadeEntry kf;
							kf.snap = it_snap->second;
							kf.start_time_sec = now_sec;
							g_kill_fade_entries.push_back(kf);
							g_last_alive.erase(it_snap);
						}
					}

					// Bullet tracer: одна линия на килл — используем последний выстрел по этому игроку
					if (g_esp_bullet_tracer && last_it != g_pending_shots.end()) {
						BulletTracerEntry tr;
						tr.muzzle[0] = last_it->muzzle[0];
						tr.muzzle[1] = last_it->muzzle[1];
						tr.muzzle[2] = last_it->muzzle[2];
						tr.hit[0] = last_it->hit[0];
						tr.hit[1] = last_it->hit[1];
						tr.hit[2] = last_it->hit[2];
						tr.start_time_sec = now_sec;
						g_bullet_tracers.push_back(tr);
					}
					if (g_esp_hit_marker && last_it != g_pending_shots.end()) {
						HitMarkerEntry hm;
						hm.hit[0] = last_it->hit[0];
						hm.hit[1] = last_it->hit[1];
						hm.hit[2] = last_it->hit[2];
						hm.start_time_sec = now_sec;
						g_hit_markers.push_back(hm);
					}
					if (g_esp_hit_sparks && last_it != g_pending_shots.end()) {
						int spark_count = g_esp_hit_sparks_count;
						if (spark_count < 4) spark_count = 4;
						if (spark_count > 80) spark_count = 80;
						float spread = g_esp_hit_sparks_spread;
						if (spread < 0.1f) spread = 0.1f;
						if (spread > 2.0f) spread = 2.0f;
						for (int si = 0; si < spark_count; ++si) {
							uint32_t s = soul_mix32((uint32_t)p.base, soul_mix32((uint32_t)si + 1u, (uint32_t)(now_sec * 1000000.0)));
							float u0 = (float)(s & 1023u) / 1023.f;
							float u1 = (float)((s >> 10) & 1023u) / 1023.f;
							float u2 = (float)((s >> 20) & 1023u) / 1023.f;
							float az = 6.28318530718f * u0;
							float el = (-0.22f + 0.74f * u1) * (0.55f + 0.45f * spread);
							float ce = cosf(el), se = sinf(el);
							float cone = 0.55f + 0.75f * spread;
							float dir_x = cosf(az) * ce * cone;
							float dir_y = se + 0.08f;
							float dir_z = sinf(az) * ce * cone;
							float spd = 0.95f + 3.85f * u2;
							HitSparkEntry sp{};
							sp.origin[0] = last_it->hit[0];
							sp.origin[1] = last_it->hit[1];
							sp.origin[2] = last_it->hit[2];
							sp.vel[0] = dir_x * spd;
							sp.vel[1] = dir_y * spd;
							sp.vel[2] = dir_z * spd;
							sp.life_sec = (g_esp_hit_sparks_duration_sec < 0.08f) ? 0.08f : g_esp_hit_sparks_duration_sec;
							sp.thick = 1.0f + 1.2f * u1;
							sp.start_time_sec = now_sec;
							sp.seed = s;
							g_hit_sparks.push_back(sp);
						}
					}
					if (g_esp_kill_sound) {
						std::vector<KillSoundItem> ks;
						kill_sound::scan_folder(ks);
						if (!ks.empty()) {
							int i = g_esp_kill_sound_index;
							if (i < 0) i = 0;
							if (i >= (int)ks.size()) i = 0;
							kill_sound::play_file(ks[(size_t)i].path, g_esp_kill_sound_volume);
						}
					}
					// Удаляем все выстрелы, связанные с этим игроком (они больше не нужны)
					for (auto it = g_pending_shots.begin(); it != g_pending_shots.end(); ) {
						if (it->player_base == p.base) it = g_pending_shots.erase(it);
						else ++it;
					}
				}
				// Игрок больше невалиден/вне мира — очищаем его следы.
				g_prev_hp.erase(id);
				g_last_alive.erase(id);
				g_smooth_elements_state.erase(id);
				s_arrow_anim_map.erase(id);
				continue;
			}

			float feet[2], head[2];
			float w_feet[3] = { p.x, p.y, p.z };
			float w_head[3] = { p.x, p.y + 1.8f, p.z };
			bool w2s_feet = world_to_screen(w_feet, feet, g_view_matrix, screen_w, screen_h);
			bool w2s_head = world_to_screen(w_head, head, g_view_matrix, screen_w, screen_h);
			ImVec2 targetScreen(0, 0);
			world_to_screen_from_matrix(g_view_matrix, p.x, p.y, p.z, screen_w, screen_h, &targetScreen);

			bool really_on_screen = w2s_feet && w2s_head;
			if (really_on_screen) {
				float h_test = (std::abs)(head[1] - feet[1]);
				float w_test = h_test * 0.5f;
				float box_x_t = floorf(head[0] - w_test * 0.5f);
				float box_y_t = floorf(head[1]);
				ImVec2 box_min(box_x_t, box_y_t);
				ImVec2 box_max(box_x_t + floorf(w_test), floorf(feet[1]));
				if (box_max.x < 0 || box_min.x > screen_w || box_max.y < 0 || box_min.y > screen_h)
					really_on_screen = false;
			}

			float target_arrow_alpha = (!really_on_screen && g_esp_oof_arrows) ? player_alpha : 0.f;
			float& arrow_alpha = s_arrow_anim_map[id];
			if (dt > 0) {
				float change = dt * 5.f;
				if (arrow_alpha < target_arrow_alpha) arrow_alpha = (std::min)(arrow_alpha + change, target_arrow_alpha);
				else if (arrow_alpha > target_arrow_alpha) arrow_alpha = (std::max)(arrow_alpha - change, target_arrow_alpha);
			}
			if (arrow_alpha > 0.01f && g_esp_oof_arrows) {
				ImU32 arr_col = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_arrows[0], g_esp_color_arrows[1], g_esp_color_arrows[2], g_esp_color_arrows[3]));

				ImVec2 arrowTarget = targetScreen;
				// Логика как в external: берём x,y,w из матрицы, делим на w, при w<0 инвертируем, и используем NDC для направления
				if (!really_on_screen) {
					const float* m = g_view_matrix;
					float ex = p.x, ey = p.y + 0.9f, ez = p.z; // небольшой сдвиг по высоте, чтобы указывать ближе к центру модели
					float x = m[0]*ex + m[4]*ey + m[8]*ez  + m[12];
					float y = m[1]*ex + m[5]*ey + m[9]*ez  + m[13];
					float w = m[3]*ex + m[7]*ey + m[11]*ez + m[15];

					if (std::fabs(w) < 1e-4f) {
						arrowTarget = crosshair;
					} else {
						float ndc_x = x / w;
						float ndc_y = y / w;
						if (w < 0.f) {
							ndc_x *= -1.0f;
							ndc_y *= -1.0f;
						}

						arrowTarget.x = (ndc_x + 1.0f) * 0.5f * screen_w;
						arrowTarget.y = (1.0f - ndc_y) * 0.5f * screen_h;
					}
				}

				DrawDirectionArrow(draw, crosshair, arrowTarget, arrow_alpha, arr_col);
			}
			if (!really_on_screen)
				continue;

			if (!w2s_feet || !w2s_head)
				continue;
			float h = (std::abs)(head[1] - feet[1]);
			float w = h * 0.5f;
			if (h < 2.f) continue;
			float box_x = floorf(head[0] - w * 0.5f);
			float box_y = floorf(head[1]);
			float box_w = floorf(w);
			float box_h = floorf(feet[1] - head[1]);
			ImVec2 min_p(box_x, box_y);
			ImVec2 max_p(box_x + box_w, box_y + box_h);
			const float gap_from_box = 3.f;
			const float bar_w = 2.5f;
			if (g_esp_filled)
			{
				ImU32 fill_col = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_hitbox_fill[0], g_esp_color_hitbox_fill[1], g_esp_color_hitbox_fill[2], g_esp_color_hitbox_fill[3] * 0.35f));
				draw->AddRectFilled(min_p, max_p, mul_alpha_u32(fill_col, player_alpha));
			}
			if (g_esp_box)
			{
				draw_gradient_box(draw, min_p, max_p, mul_alpha_u32(vis_box_top, player_alpha), mul_alpha_u32(vis_box_bot, player_alpha), mul_alpha_u32(outline_color, player_alpha));
			}
			if (g_esp_corner_box)
				draw_corner_box_gradient(draw, min_p, max_p, mul_alpha_u32(vis_box_top, player_alpha), mul_alpha_u32(vis_box_bot, player_alpha), 1.0f);

			// Snaplines: от центра верха/низа экрана к верхней/нижней точке бокса
			{
				ImVec2 crosshair(screen_w * 0.5f, screen_h * 0.5f);
				ImU32 snap_col = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_snaplines[0], g_esp_color_snaplines[1], g_esp_color_snaplines[2], g_esp_color_snaplines[3])), player_alpha);
				if (g_esp_snaplines_top)
					draw->AddLine(ImVec2(crosshair.x, 0.f), ImVec2(min_p.x + box_w * 0.5f, min_p.y), snap_col, 1.f);
				if (g_esp_snaplines_bottom)
					draw->AddLine(ImVec2(crosshair.x, screen_h), ImVec2(min_p.x + box_w * 0.5f, max_p.y), snap_col, 1.f);
			}

			// Step circles под ногами при движении (external g_stepCircles)
			if (g_esp_circle) {
				uintptr_t pid_key = (uintptr_t)p.base;
				if (!pid_key) pid_key = (uintptr_t)id;
				auto& state = g_circleState[pid_key];
				float pos3[3] = { p.x, p.y, p.z };
				if (!state.has_any) {
					state.last_pos[0]=pos3[0]; state.last_pos[1]=pos3[1]; state.last_pos[2]=pos3[2];
					state.last_time = now_sec;
					state.has_any = true;
					StepCircleData sc; sc.pos[0]=pos3[0]; sc.pos[1]=pos3[1]; sc.pos[2]=pos3[2]; sc.spawnTime=now_sec; sc.alpha=0.f;
					g_stepCircles.push_back(sc);
				} else {
					float dx = pos3[0]-state.last_pos[0], dz = pos3[2]-state.last_pos[2];
					float dist = std::sqrt(dx*dx+dz*dz);
					if (dist > 1.5f && (now_sec - state.last_time) > 0.35) {
						StepCircleData sc; sc.pos[0]=pos3[0]; sc.pos[1]=pos3[1]; sc.pos[2]=pos3[2]; sc.spawnTime=now_sec; sc.alpha=0.f;
						g_stepCircles.push_back(sc);
						state.last_pos[0]=pos3[0]; state.last_pos[1]=pos3[1]; state.last_pos[2]=pos3[2];
						state.last_time = now_sec;
					}
				}
			}
			// Сохраняем снапшот для Kill Animated (живой и реально на экране),
			// с нормализованными значениями HP/Armor в диапазоне 0..1, чтобы
			// при смерти бары показывали фактическое здоровье, а не "фул".
			if (g_kill_animated) {
				int snap_hp = (p.health < 0) ? 0 : (p.health > 100) ? 100 : p.health;
				int snap_arm = (p.armor < 0) ? 0 : (p.armor > 100) ? 100 : p.armor;
				KillFadeSnapshot snap;
				snap.player = p;
				snap.anim_health = snap_hp / 100.f;
				snap.anim_armor = snap_arm / 100.f;
				g_last_alive[id] = snap;
			}
			int hp = (curr_hp < 0) ? 0 : (curr_hp > 100) ? 100 : curr_hp;
			int arm = (p.armor < 0) ? 0 : (p.armor > 100) ? 100 : p.armor;
			// Анимация HP-бара при уменьшении/увеличении
			auto hp_ins = s_display_hp.try_emplace(p.base, (float)hp);
			float& disp_hp = hp_ins.first->second;
			if (!hp_ins.second) {
				float diff = (float)hp - disp_hp;
				disp_hp += diff * (1.f - (std::exp)(-s_bar_anim_speed * dt));
				disp_hp = (std::max)(0.f, (std::min)(100.f, disp_hp));
			}
			// Анимация армор-бара
			auto arm_ins = s_display_armor.try_emplace(p.base, (float)arm);
			float& disp_arm = arm_ins.first->second;
			if (!arm_ins.second) {
				float diff = (float)arm - disp_arm;
				disp_arm += diff * (1.f - (std::exp)(-s_bar_anim_speed * dt));
				disp_arm = (std::max)(0.f, (std::min)(100.f, disp_arm));
			}
			float esp_step = (disp_hp / 100.f);
			float bar_x = floorf(box_x - bar_w - gap_from_box);
			float bar_top = box_y;
			float bar_bottom = box_y + box_h;
			ImU32 full_hp_color = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_hp_full[0], g_esp_color_hp_full[1], g_esp_color_hp_full[2], g_esp_color_hp_full[3]));
			ImU32 low_hp_color = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_hp_low[0], g_esp_color_hp_low[1], g_esp_color_hp_low[2], g_esp_color_hp_low[3]));
			// Health bar: same height as box, 1px outline; empty part = semi-transparent black
			ImFont* hp_font = g_esp_font_hp ? g_esp_font_hp : ImGui::GetFont();
			if (g_esp_hp)
			{
				float ox = 1.f, oy = 1.f;
				draw->AddRect(
					ImVec2(floorf(bar_x - ox), floorf(bar_top - oy)),
					ImVec2(floorf(bar_x + bar_w + ox), floorf(bar_bottom + oy)),
					mul_alpha_u32(outline_color, player_alpha), 0.f, 0, 1.f);

				const ImU32 bar_empty_color = mul_alpha_u32(IM_COL32(0, 0, 0, 128), player_alpha);
				draw->AddRectFilled(
					ImVec2(floorf(bar_x), floorf(bar_top)),
					ImVec2(floorf(bar_x + bar_w), floorf(bar_bottom)),
					bar_empty_color);

				float fill_h = (bar_bottom - bar_top) * esp_step;
				fill_h = (std::max)(0.f, (std::min)(fill_h, bar_bottom - bar_top));
				float fill_top = bar_bottom - fill_h;

				ImU32 hp_top = full_hp_color;
				ImU32 hp_bot = g_esp_hp_gradient ? low_hp_color : full_hp_color;
				hp_top = mul_alpha_u32(hp_top, player_alpha);
				hp_bot = mul_alpha_u32(hp_bot, player_alpha);

				if (fill_h > 0.f)
				{
					// Мягкий, яркий, скруглённый glow через слои-тени
					if (g_esp_hp_glow)
					{
						const float pad = 2.5f;
						const float base_rounding = 5.f;
						float sh_l = bar_x - pad;
						float sh_r = bar_x + bar_w + pad;
						float sh_t = fill_top - pad;
						float sh_b = bar_bottom + pad;

						// Базовый цвет: нижний цвет бара, при Glow gradient слегка смешиваем верх/низ.
						ImU32 base_col = hp_bot;
						if (g_esp_hp_glow_gradient && g_esp_hp_gradient)
							base_col = lerp_color(hp_top, hp_bot, 0.5f);

						const int   steps = 7;
						const float max_d = 4.5f;
						for (int i = 0; i < steps; ++i)
						{
							float t = (float)i / (float)(steps - 1);        // 0..1
							float d = t * max_d;                             // радиус размытия
							float falloff = std::exp(-t * t * 2.0f);         // плавное затухание
							int alpha = (int)(26.f * falloff * player_alpha);
							if (alpha <= 0) continue;

							draw->AddRectFilled(
								ImVec2(sh_l - d, sh_t - d),
								ImVec2(sh_r + d, sh_b + d),
								color_with_alpha(base_col, alpha),
								base_rounding + d);
						}
					}

					if (g_esp_hp_gradient)
						draw->AddRectFilledMultiColor(
							ImVec2(floorf(bar_x), floorf(fill_top)),
							ImVec2(floorf(bar_x + bar_w), floorf(bar_bottom)),
							hp_top, hp_top, hp_bot, hp_bot);
					else
						draw->AddRectFilled(
							ImVec2(floorf(bar_x), floorf(fill_top)),
							ImVec2(floorf(bar_x + bar_w), floorf(bar_bottom)),
							hp_top);
				}

				// Цифры HP внутри бара (как в external) — только если меньше 100
				if (g_esp_hp_show_text && hp_font && hp > 0 && hp < 100)
				{
					char buf[16];
					snprintf(buf, sizeof(buf), "%d", hp);
					float fs = hp_font->FontSize;
					ImVec2 ts = hp_font->CalcTextSizeA(fs, FLT_MAX, 0.0f, buf);
					float tx = floorf(bar_x + (bar_w - ts.x) * 0.5f);
					float ty = floorf(fill_top - ts.y * 0.5f);
					ImU32 tc = IM_COL32(255,255,255,255);
					ImU32 oc = IM_COL32(0,0,0,255);
					draw_text_outline_1px(draw, hp_font, fs, ImVec2(tx, ty), mul_alpha_u32(tc, player_alpha), mul_alpha_u32(oc, player_alpha), buf);
				}
			}
			// Armor bar: под боксом, толщина 2.5, тот же отступ от бокса что и у HP-бара (gap_from_box)
			const float arm_bar_h = 2.5f;
			float arm_bar_y1 = floorf(max_p.y + gap_from_box);
			float arm_bar_y2 = floorf(arm_bar_y1 + arm_bar_h);
			if (g_esp_armor && arm > 0)
			{
				float ox = 1.f, oy = 1.f;
				draw->AddRect(
					ImVec2(floorf(min_p.x - ox), floorf(arm_bar_y1 - oy)),
					ImVec2(floorf(max_p.x + ox), floorf(arm_bar_y2 + oy)),
					mul_alpha_u32(outline_color, player_alpha), 0.f, 0, 1.f);

				const ImU32 bar_empty_color = mul_alpha_u32(IM_COL32(0, 0, 0, 128), player_alpha);
				draw->AddRectFilled(
					ImVec2(floorf(min_p.x), floorf(arm_bar_y1)),
					ImVec2(floorf(max_p.x), floorf(arm_bar_y2)),
					bar_empty_color);

				float arm_step = disp_arm / 100.f;
				float fill_w = (max_p.x - min_p.x) * arm_step;
				fill_w = (std::max)(0.f, (std::min)(fill_w, max_p.x - min_p.x));

				if (fill_w > 0.f)
				{
					ImU32 armor_col = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(
						g_esp_color_armor[0], g_esp_color_armor[1], g_esp_color_armor[2], g_esp_color_armor[3])), player_alpha);
					ImU32 armor_low_col = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(
						g_esp_color_armor_low[0], g_esp_color_armor_low[1], g_esp_color_armor_low[2], g_esp_color_armor_low[3])), player_alpha);

					float fill_r = min_p.x + fill_w;

					// Тот же тип glow через мягкие слои-тени
					if (g_esp_armor_glow)
					{
						const float pad = 2.5f;
						const float base_rounding = 5.f;
						float sh_l = min_p.x - pad;
						float sh_r = fill_r + pad;
						float sh_t = arm_bar_y1 - pad;
						float sh_b = arm_bar_y2 + pad;

						// Базовый цвет: основной цвет армора, при Glow gradient слегка смешиваем low/main.
						ImU32 base_col = armor_col;
						if (g_esp_armor_glow_gradient && g_esp_armor_gradient)
							base_col = lerp_color(armor_low_col, armor_col, 0.5f);

						const int   steps = 7;
						const float max_d = 4.5f;
						for (int i = 0; i < steps; ++i)
						{
							float t = (float)i / (float)(steps - 1);
							float d = t * max_d;
							float falloff = std::exp(-t * t * 2.0f);
							int alpha = (int)(26.f * falloff * player_alpha);
							if (alpha <= 0) continue;

							draw->AddRectFilled(
								ImVec2(floorf(sh_l - d), floorf(sh_t - d)),
								ImVec2(floorf(sh_r + d), floorf(sh_b + d)),
								color_with_alpha(base_col, alpha),
								base_rounding + d);
						}
					}

					if (g_esp_armor_gradient)
						draw->AddRectFilledMultiColor(
							ImVec2(floorf(min_p.x), floorf(arm_bar_y1)),
							ImVec2(floorf(fill_r), floorf(arm_bar_y2)),
							armor_low_col, armor_col, armor_col, armor_low_col);
					else
						draw->AddRectFilled(
							ImVec2(floorf(min_p.x), floorf(arm_bar_y1)),
							ImVec2(floorf(fill_r), floorf(arm_bar_y2)),
							armor_col);
				}

				// Цифры Armor внутри бара — только если меньше 100
				if (g_esp_armor_show_text && hp_font && arm > 0 && arm < 100)
				{
					char buf[16];
					snprintf(buf, sizeof(buf), "%d", arm);
					float fs = hp_font->FontSize;
					ImVec2 ts = hp_font->CalcTextSizeA(fs, FLT_MAX, 0.0f, buf);
					float tx = floorf(min_p.x + ((max_p.x - min_p.x) - ts.x) * 0.5f);
					float ty = floorf(arm_bar_y1 + (arm_bar_h - ts.y) * 0.5f);
					ImU32 tc = IM_COL32(255,255,255,255);
					ImU32 oc = IM_COL32(0,0,0,255);
					draw_text_outline_1px(draw, hp_font, fs, ImVec2(tx, ty), mul_alpha_u32(tc, player_alpha), mul_alpha_u32(oc, player_alpha), buf);
				}
			}
			// Money / HK / Ping справа от бокса — порядок: Money, HK, Ping; тень как у HK (не обводка)
			{
				float rightX = max_p.x + 4.f;
				float rightY = min_p.y;
				float fs = hp_font ? hp_font->FontSize : 13.f;
				const float line_h = fs + 1.f;
				const bool show_hk = (p.armor > 0) && (g_esp_armor || g_esp_armor_flag_force);
				if (g_esp_money && p.money > 0)
				{
					char buf[32];
					snprintf(buf, sizeof(buf), "$%d", p.money);
					ImVec2 pos(rightX, rightY);
					ImU32 colMain = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_money[0], g_esp_color_money[1], g_esp_color_money[2], g_esp_color_money[3])), player_alpha);
					if (g_esp_money_gradient) {
						ImU32 colL = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_money_grad[0], g_esp_color_money_grad[1], g_esp_color_money_grad[2], g_esp_color_money_grad[3])), player_alpha);
						draw_text_soft_shadow_gradient(draw, hp_font, fs, pos, colL, colMain, buf, g_esp_money_gradient_anim_left, g_esp_money_gradient_anim_right);
					} else {
						draw_text_soft_shadow(draw, hp_font, fs, pos, colMain, buf);
					}
					rightY += line_h;
				}
				if (show_hk && hp_font)
				{
					ImVec2 pos(rightX, rightY);
					ImU32 colMain = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_armor_flag[0], g_esp_color_armor_flag[1], g_esp_color_armor_flag[2], g_esp_color_armor_flag[3])), player_alpha);
					if (g_esp_armor_flag_gradient) {
						ImU32 colL = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_armor_flag_grad[0], g_esp_color_armor_flag_grad[1], g_esp_color_armor_flag_grad[2], g_esp_color_armor_flag_grad[3])), player_alpha);
						draw_text_soft_shadow_gradient(draw, hp_font, fs, pos, colL, colMain, "HK", g_esp_armor_flag_gradient_anim_left, g_esp_armor_flag_gradient_anim_right);
					} else {
						draw_text_soft_shadow(draw, hp_font, fs, pos, colMain, "HK");
					}
					rightY += line_h;
				}
				if (g_esp_ping && p.ping >= 0)
				{
					char buf[32];
					snprintf(buf, sizeof(buf), "%dms", p.ping);
					ImVec2 pos(rightX, rightY);
					ImU32 colMain = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_ping[0], g_esp_color_ping[1], g_esp_color_ping[2], g_esp_color_ping[3])), player_alpha);
					if (g_esp_ping_gradient) {
						ImU32 colL = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_ping_grad[0], g_esp_color_ping_grad[1], g_esp_color_ping_grad[2], g_esp_color_ping_grad[3])), player_alpha);
						draw_text_soft_shadow_gradient(draw, hp_font, fs, pos, colL, colMain, buf, g_esp_ping_gradient_anim_left, g_esp_ping_gradient_anim_right);
					} else {
						draw_text_soft_shadow(draw, hp_font, fs, pos, colMain, buf);
					}
					rightY += line_h;
				}
				if (g_esp_device_enabled && hp_font)
				{
					auto draw_dev = [&](const char* text, bool prop) {
						if (!prop) return;
						ImVec2 pos(rightX, rightY);
						ImU32 colMain = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_device[0], g_esp_color_device[1], g_esp_color_device[2], g_esp_color_device[3])), player_alpha);
						ImU32 colL = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_device_grad[0], g_esp_color_device_grad[1], g_esp_color_device_grad[2], g_esp_color_device_grad[3])), player_alpha);
						draw_text_soft_shadow_gradient(draw, hp_font, fs, pos, colL, colMain, text, g_esp_device_gradient_anim_left, g_esp_device_gradient_anim_right);
						rightY += line_h;
					};
					// Device flags removed in 1.0.0 (no Photon)
				}
				if (g_esp_switching && hp_font) {
					float sw_a = switching_display_alpha(p.base, now_sec);
					if (sw_a > 0.01f) {
						ImVec2 pos(rightX, rightY);
						float comb = player_alpha * sw_a;
						ImU32 colMain = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_switching[0], g_esp_color_switching[1], g_esp_color_switching[2], g_esp_color_switching[3])), comb);
						if (g_esp_switching_gradient) {
							ImU32 colL = mul_alpha_u32(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_switching_grad[0], g_esp_color_switching_grad[1], g_esp_color_switching_grad[2], g_esp_color_switching_grad[3])), comb);
							draw_text_soft_shadow_gradient(draw, hp_font, fs, pos, colL, colMain, "SWITCHING", g_esp_switching_gradient_anim_left, g_esp_switching_gradient_anim_right);
						} else {
							draw_text_soft_shadow(draw, hp_font, fs, pos, colMain, "SWITCHING");
						}
						rightY += line_h;
					}
				}
			}
			// Оружие: тень как у HK (чёрная +1,+1), затем основной текст и иконка
			if (g_esp_weapon && !p.weapon.empty())
			{
				ImFont* pixel_font = g_esp_font_hp ? g_esp_font_hp : ImGui::GetFont();
				float name_fs = pixel_font ? pixel_font->FontSize : 10.f;
				float weapon_block_y = floorf(arm_bar_y2 + 2.f);
				ImU32 weapon_col_main = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_weapon[0], g_esp_color_weapon[1], g_esp_color_weapon[2], g_esp_color_weapon[3]));
				ImU32 weapon_col_grad = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_weapon_grad[0], g_esp_color_weapon_grad[1], g_esp_color_weapon_grad[2], g_esp_color_weapon_grad[3]));
				auto draw_weapon_block = [&](const std::string& weapon_name, float alpha_mul) {
					if (weapon_name.empty() || alpha_mul <= 0.01f) return;
					ImU32 col_main = mul_alpha_u32(weapon_col_main, alpha_mul);
					ImU32 col_grad = mul_alpha_u32(weapon_col_grad, alpha_mul);
					ImVec2 name_sz = pixel_font ? pixel_font->CalcTextSizeA(name_fs, FLT_MAX, 0.0f, weapon_name.c_str()) : ImGui::CalcTextSize(weapon_name.c_str());
					float name_x = floorf(box_x + (box_w - name_sz.x) * 0.5f);
					float content_y = weapon_block_y;
					if (g_esp_weapon_text)
					{
						draw_text_soft_shadow_gradient(draw, pixel_font, name_fs, ImVec2(name_x, content_y),
							col_grad, col_main, weapon_name.c_str(), g_esp_weapon_gradient_anim_left, g_esp_weapon_gradient_anim_right);
						content_y += name_sz.y + 1.f;
					}
					const char* icon = weapon_glyph_for_name(weapon_name);
					if (g_esp_weapon_icon && icon && g_esp_font_wicons)
					{
						float icon_fs = WEAPON_ICON_SIZE_PX;
						ImVec2 icon_sz = g_esp_font_wicons->CalcTextSizeA(icon_fs, FLT_MAX, 0.0f, icon);
						float icon_x = floorf(box_x + (box_w - icon_sz.x) * 0.5f);
						draw_text_soft_shadow_gradient(draw, g_esp_font_wicons, icon_fs, ImVec2(icon_x, content_y),
							col_grad, col_main, icon, g_esp_weapon_gradient_anim_left, g_esp_weapon_gradient_anim_right);
					}
				};
				if (g_esp_smooth_elements && smooth_state && smooth_state->weapon_blend < 0.999f && smooth_state->weapon_prev != smooth_state->weapon_curr) {
					draw_weapon_block(smooth_state->weapon_prev, player_alpha * (1.0f - smooth_state->weapon_blend));
					draw_weapon_block(smooth_state->weapon_curr, player_alpha * smooth_state->weapon_blend);
				}
				else {
					const std::string& draw_weapon = (g_esp_smooth_elements && smooth_state) ? smooth_state->weapon_curr : p.weapon;
					draw_weapon_block(draw_weapon, player_alpha);
				}
			}
			// Ник + аватар: Verdana, тень как у оружия (+1,+1 чёрная)
			if (g_esp_name && !p.name.empty())
			{
				ImFont* name_font = g_esp_font_hp ? g_esp_font_hp : ImGui::GetFont();
				const float name_fs = name_font ? name_font->FontSize : 10.f;
				ImVec2 name_sz = name_font ? name_font->CalcTextSizeA(name_fs, FLT_MAX, 0.0f, p.name.c_str()) : ImGui::CalcTextSize(p.name.c_str());
				const float contentBottomY = box_y - 3.f;
				const float avatarSize = 12.f;
				const float gap = 3.f;
				ImU32 name_color = mul_alpha_u32(hidden ? invis_col : ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_name[0], g_esp_color_name[1], g_esp_color_name[2], g_esp_color_name[3])), player_alpha);
				void* avatar_tex = nullptr;
				if (g_esp_avatar && false) // avatars disabled in 1.0.0 (no Photon)
				{
					auto it = s_avatar_cache.find((uint32_t)0);
					avatar_tex = (it != s_avatar_cache.end()) ? it->second : nullptr;
				}
				if (avatar_tex)
				{
					float totalW = avatarSize + gap + name_sz.x;
					float startX = floorf(box_x + (box_w - totalW) * 0.5f);
					float drawY = floorf(contentBottomY - avatarSize);
					draw->AddImageRounded((ImTextureID)avatar_tex, ImVec2(startX, drawY), ImVec2(startX + avatarSize, drawY + avatarSize), ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), mul_alpha_u32(IM_COL32(255, 255, 255, 255), player_alpha), avatarSize * 0.22f);
					ImVec2 pos(floorf(startX + avatarSize + gap), floorf(drawY - 2.f));
					// Ник с опциональным градиентом
					ImU32 colMain = name_color;
					if (g_esp_name_gradient) {
						ImU32 colL = ImGui::ColorConvertFloat4ToU32(ImVec4(
							g_esp_color_name_grad[0], g_esp_color_name_grad[1], g_esp_color_name_grad[2], g_esp_color_name_grad[3]));
						colL = mul_alpha_u32(colL, player_alpha);
						draw_text_soft_shadow_gradient(draw, name_font, name_fs, pos, colL, colMain, p.name.c_str(), g_esp_name_gradient_anim_left, g_esp_name_gradient_anim_right);
					} else {
						draw_text_soft_shadow(draw, name_font, name_fs, pos, colMain, p.name.c_str());
					}
				}
				else
				{
					float name_x = floorf(box_x + (box_w - name_sz.x) * 0.5f);
					float name_y = floorf(contentBottomY - name_sz.y);
					ImVec2 pos(name_x, name_y);
					// Ник с опциональным градиентом слева-направо
					ImU32 colMain = name_color;
					if (g_esp_name_gradient) {
						ImU32 colL = ImGui::ColorConvertFloat4ToU32(ImVec4(
							g_esp_color_name_grad[0], g_esp_color_name_grad[1], g_esp_color_name_grad[2], g_esp_color_name_grad[3]));
						colL = mul_alpha_u32(colL, player_alpha);
						draw_text_soft_shadow_gradient(draw, name_font, name_fs, pos, colL, colMain, p.name.c_str(), g_esp_name_gradient_anim_left, g_esp_name_gradient_anim_right);
					} else {
						draw_text_soft_shadow(draw, name_font, name_fs, pos, colMain, p.name.c_str());
					}
				}
			}
			// Skeleton: коррекция по бедрам
			if (g_esp_skeleton && p.has_skeleton && (std::abs)(p.skeleton.Neck.position[0]) > 0.01f)
			{
				PlayerData p_draw = p;
				skeleton_correct_by_hip(p_draw);
				if (p_draw.skeleton.Neck.position[0] != 0 || p_draw.skeleton.Neck.position[1] != 0 || p_draw.skeleton.Neck.position[2] != 0)
				{
					ImU32 sk_color = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_skeleton[0], g_esp_color_skeleton[1], g_esp_color_skeleton[2], g_esp_color_skeleton[3]));
					render_skeleton_lines(draw, g_view_matrix, p_draw.skeleton, mul_alpha_u32(sk_color, player_alpha), screen_w, screen_h);
				}
			}
			// Chams (fill) + Glow — привязка к костям/хитбоксам 1:1 как в chams exxx
			if ((g_esp_hitbox_outline_fill || g_esp_hitbox_glow) && p.has_skeleton && p.skeleton_data.has_data)
			{
				PlayerData p_draw = p;
				skeleton_correct_by_hip(p_draw);
				float chams_top[4], chams_bottom[4];
				make_animated_gradient_colors(g_esp_color_hitbox_fill, g_esp_color_hitbox_fill_bottom, g_esp_chams_gradient_anim_left, g_esp_chams_gradient_anim_right, chams_top, chams_bottom);
				draw_hitbox_outline_clipper(draw, g_view_matrix, screen_w, screen_h, p_draw, g_esp_hitbox_glow ? &s_glow_triangles : nullptr, player_alpha, chams_top, chams_bottom);
			}
			// Обновляем предыдущее HP для детекта будущего килла
			g_prev_hp[id] = curr_hp;
		}

		if (g_esp_switching) {
			std::unordered_set<uint64_t> present_bases;
			for (const auto& pl : g_players) {
				if (pl.base) present_bases.insert(pl.base);
			}
			for (auto it = g_switch_prev_weapon.begin(); it != g_switch_prev_weapon.end(); ) {
				if (present_bases.find(it->first) == present_bases.end()) it = g_switch_prev_weapon.erase(it);
				else ++it;
			}
			for (auto it = g_weapon_switch_anim.begin(); it != g_weapon_switch_anim.end(); ) {
				if (present_bases.find(it->first) == present_bases.end()) it = g_weapon_switch_anim.erase(it);
				else ++it;
			}
		}

		// Kill Animated / Soul: снапшот тела; ESP — только при Death Animation; Soul — свой таймлайн (Duration + Fade out)
		const bool kill_fade_req = (g_kill_animated && g_kill_fade_duration_sec > 0.01f);
		const bool soul_fade_req = (g_soul_animation && soul_timeline_total_sec() > 0.01f);
		if (kill_fade_req || soul_fade_req) {
			float dur_kill = kill_fade_req ? g_kill_fade_duration_sec : 0.f;
			float dur_entry = soul_fade_req ? (std::max)(dur_kill, soul_timeline_total_sec()) : dur_kill;
			auto apply_alpha = [](ImU32 c, float alpha) -> ImU32 {
				int a = (int)((float)((c >> 24) & 0xFF) * alpha);
				if (a > 255) a = 255;
				return (c & 0x00FFFFFF) | ((ImU32)a << 24);
			};
			float kill_box_top_f[4], kill_box_bot_f[4];
			make_animated_gradient_colors(g_esp_color_box, g_esp_color_box_grad, g_esp_box_gradient_anim_left, g_esp_box_gradient_anim_right, kill_box_top_f, kill_box_bot_f);
			ImU32 kill_box_color_top = ImGui::ColorConvertFloat4ToU32(ImVec4(kill_box_top_f[0], kill_box_top_f[1], kill_box_top_f[2], kill_box_top_f[3]));
			ImU32 kill_box_color_bottom = ImGui::ColorConvertFloat4ToU32(ImVec4(kill_box_bot_f[0], kill_box_bot_f[1], kill_box_bot_f[2], kill_box_bot_f[3]));
			for (auto it = g_kill_fade_entries.begin(); it != g_kill_fade_entries.end(); ) {
				float elapsed = (float)(now_sec - it->start_time_sec);
				if (elapsed >= dur_entry) { it = g_kill_fade_entries.erase(it); continue; }
				float alpha = (kill_fade_req && dur_kill > 0.01f) ? (1.f - elapsed / dur_kill) : 0.f;
				if (alpha < 0.f) alpha = 0.f;
				const KillFadeSnapshot& s = it->snap;
				const PlayerData& p = s.player;
				float w_feet[3] = { p.x, p.y, p.z };
				float w_head[3] = { p.x, p.y + 1.8f, p.z };
				float s_bot[2], s_top[2];
				if (!world_to_screen(w_feet, s_bot, g_view_matrix, screen_w, screen_h) || !world_to_screen(w_head, s_top, g_view_matrix, screen_w, screen_h)) {
					++it; continue;
				}
				float h = (std::abs)(s_bot[1] - s_top[1]);
				float w = h * 0.5f;
				if (g_kill_animated && h < 2.f) { ++it; continue; }

				ImVec2 min_p(0.f, 0.f), max_p(0.f, 0.f);
				float box_x = 0.f, box_y = 0.f, box_w = 0.f, box_h = 0.f, bar_x = 0.f, bar_top = 0.f, bar_bottom = 0.f;
				const float gap_from_box = 3.f;
				const float bar_w = 2.5f;
				ImU32 outline_color = IM_COL32(0, 0, 0, 255);

				if (g_kill_animated) {
				box_x = floorf(s_top[0] - w * 0.5f);
				box_y = floorf(s_top[1]);
				box_w = floorf(w);
				box_h = floorf(s_bot[1] - s_top[1]);
				min_p = ImVec2(box_x, box_y);
				max_p = ImVec2(box_x + box_w, box_y + box_h);
				bar_x = floorf(box_x - bar_w - gap_from_box);
				bar_top = box_y;
				bar_bottom = box_y + box_h;

				if (g_esp_filled) {
					ImU32 fill_col = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_hitbox_fill[0], g_esp_color_hitbox_fill[1], g_esp_color_hitbox_fill[2], g_esp_color_hitbox_fill[3] * 0.35f));
					draw->AddRectFilled(min_p, max_p, apply_alpha(fill_col, alpha));
				}
				if (g_esp_box) {
					draw_gradient_box(draw, min_p, max_p, apply_alpha(kill_box_color_top, alpha), apply_alpha(kill_box_color_bottom, alpha), apply_alpha(outline_color, alpha));
				}
				if (g_esp_corner_box)
					draw_corner_box_gradient(draw, min_p, max_p, apply_alpha(kill_box_color_top, alpha), apply_alpha(kill_box_color_bottom, alpha), 1.0f);
				if (g_esp_snaplines_top)
					draw->AddLine(ImVec2(crosshair.x, 0.f), ImVec2(min_p.x + box_w * 0.5f, min_p.y), apply_alpha(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_snaplines[0], g_esp_color_snaplines[1], g_esp_color_snaplines[2], g_esp_color_snaplines[3])), alpha), 1.f);
				if (g_esp_snaplines_bottom)
					draw->AddLine(ImVec2(crosshair.x, screen_h), ImVec2(min_p.x + box_w * 0.5f, max_p.y), apply_alpha(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_snaplines[0], g_esp_color_snaplines[1], g_esp_color_snaplines[2], g_esp_color_snaplines[3])), alpha), 1.f);

				ImFont* hp_font = g_esp_font_hp ? g_esp_font_hp : ImGui::GetFont();
				if (g_esp_hp) {
					draw->AddRect(ImVec2(floorf(bar_x - 1.f), floorf(bar_top - 1.f)), ImVec2(floorf(bar_x + bar_w + 1.f), floorf(bar_bottom + 1.f)), apply_alpha(outline_color, alpha), 0.f, 0, 1.f);
					draw->AddRectFilled(ImVec2(floorf(bar_x), floorf(bar_top)), ImVec2(floorf(bar_x + bar_w), floorf(bar_bottom)), apply_alpha(IM_COL32(0, 0, 0, 128), alpha));
					float esp_step = s.anim_health;
					float fill_h = (bar_bottom - bar_top) * esp_step;
					fill_h = (std::max)(0.f, (std::min)(fill_h, bar_bottom - bar_top));
					float fill_top = bar_bottom - fill_h;
					ImU32 full_hp = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_hp_full[0], g_esp_color_hp_full[1], g_esp_color_hp_full[2], g_esp_color_hp_full[3]));
					ImU32 low_hp = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_hp_low[0], g_esp_color_hp_low[1], g_esp_color_hp_low[2], g_esp_color_hp_low[3]));
					ImU32 hp_top = full_hp;
					ImU32 hp_bot = g_esp_hp_gradient ? low_hp : full_hp;
					if (fill_h > 0.f) {
						// Glow для HP-бара во время Kill Animated, плавно затухающий по alpha
						if (g_esp_hp_glow) {
							const float pad = 2.5f;
							const float base_rounding = 5.f;
							float sh_l = bar_x - pad;
							float sh_r = bar_x + bar_w + pad;
							float sh_t = fill_top - pad;
							float sh_b = bar_bottom + pad;

							ImU32 base_col = hp_bot;
							if (g_esp_hp_glow_gradient && g_esp_hp_gradient)
								base_col = lerp_color(hp_top, hp_bot, 0.5f);

							const int   steps = 7;
							const float max_d = 4.5f;
							for (int i = 0; i < steps; ++i)
							{
								float t = (float)i / (float)(steps - 1);
								float d = t * max_d;
								float falloff = std::exp(-t * t * 2.0f);
								int a_local = (int)(26.f * falloff);
								if (a_local <= 0) continue;
								ImU32 col_layer = apply_alpha(color_with_alpha(base_col, a_local), alpha);
								draw->AddRectFilled(
									ImVec2(sh_l - d, sh_t - d),
									ImVec2(sh_r + d, sh_b + d),
									col_layer,
									base_rounding + d);
							}
						}

						if (g_esp_hp_gradient)
							draw->AddRectFilledMultiColor(ImVec2(floorf(bar_x), floorf(fill_top)), ImVec2(floorf(bar_x + bar_w), floorf(bar_bottom)),
								apply_alpha(hp_top, alpha), apply_alpha(hp_top, alpha), apply_alpha(hp_bot, alpha), apply_alpha(hp_bot, alpha));
						else
							draw->AddRectFilled(ImVec2(floorf(bar_x), floorf(fill_top)), ImVec2(floorf(bar_x + bar_w), floorf(bar_bottom)), apply_alpha(hp_top, alpha));
					}
					int hp_val = (int)(s.anim_health * 100.f);
					if (g_esp_hp_show_text && hp_font && hp_val > 0 && hp_val < 100) {
						char buf[16]; snprintf(buf, sizeof(buf), "%d", hp_val);
						float fs = hp_font->FontSize;
						ImVec2 ts = hp_font->CalcTextSizeA(fs, FLT_MAX, 0.0f, buf);
						float tx = floorf(bar_x + (bar_w - ts.x) * 0.5f);
						float ty = floorf(fill_top - ts.y * 0.5f);
						draw_text_outline_1px(draw, hp_font, fs, ImVec2(tx, ty), apply_alpha(IM_COL32(255,255,255,255), alpha), apply_alpha(outline_color, alpha), buf);
					}
				}
				const float arm_bar_h = 2.5f;
				float arm_bar_y1 = floorf(max_p.y + gap_from_box);
				float arm_bar_y2 = floorf(arm_bar_y1 + arm_bar_h);
				if (g_esp_armor && p.armor > 0) {
					draw->AddRect(ImVec2(floorf(min_p.x - 1.f), floorf(arm_bar_y1 - 1.f)), ImVec2(floorf(max_p.x + 1.f), floorf(arm_bar_y2 + 1.f)), apply_alpha(outline_color, alpha), 0.f, 0, 1.f);
					float arm_step = s.anim_armor;
					float fill_w = (max_p.x - min_p.x) * arm_step;
					fill_w = (std::max)(0.f, (std::min)(fill_w, max_p.x - min_p.x));
					if (fill_w > 0.f) {
						ImU32 armor_col = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_armor[0], g_esp_color_armor[1], g_esp_color_armor[2], g_esp_color_armor[3]));
						ImU32 armor_low = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_armor_low[0], g_esp_color_armor_low[1], g_esp_color_armor_low[2], g_esp_color_armor_low[3]));
						float fill_r = min_p.x + fill_w;

						// Glow для Armor-бара во время Kill Animated
						if (g_esp_armor_glow) {
							const float pad = 2.5f;
							const float base_rounding = 5.f;
							float sh_l = min_p.x - pad;
							float sh_r = fill_r + pad;
							float sh_t = arm_bar_y1 - pad;
							float sh_b = arm_bar_y2 + pad;

							ImU32 base_col = armor_col;
							if (g_esp_armor_glow_gradient && g_esp_armor_gradient)
								base_col = lerp_color(armor_low, armor_col, 0.5f);

							const int   steps = 7;
							const float max_d = 4.5f;
							for (int i = 0; i < steps; ++i)
							{
								float t = (float)i / (float)(steps - 1);
								float d = t * max_d;
								float falloff = std::exp(-t * t * 2.0f);
								int a_local = (int)(26.f * falloff);
								if (a_local <= 0) continue;
								ImU32 col_layer = apply_alpha(color_with_alpha(base_col, a_local), alpha);
								draw->AddRectFilled(
									ImVec2(floorf(sh_l - d), floorf(sh_t - d)),
									ImVec2(floorf(sh_r + d), floorf(sh_b + d)),
									col_layer,
									base_rounding + d);
							}
						}

						if (g_esp_armor_gradient)
							draw->AddRectFilledMultiColor(ImVec2(floorf(min_p.x), floorf(arm_bar_y1)), ImVec2(floorf(fill_r), floorf(arm_bar_y2)),
								apply_alpha(armor_low, alpha), apply_alpha(armor_col, alpha), apply_alpha(armor_col, alpha), apply_alpha(armor_low, alpha));
						else
							draw->AddRectFilled(ImVec2(floorf(min_p.x), floorf(arm_bar_y1)), ImVec2(floorf(fill_r), floorf(arm_bar_y2)), apply_alpha(armor_col, alpha));
					}
					int arm_val = (int)(s.anim_armor * 100.f);
					if (g_esp_armor_show_text && hp_font && arm_val > 0 && arm_val < 100) {
						char buf[16]; snprintf(buf, sizeof(buf), "%d", arm_val);
						float fs = hp_font->FontSize;
						ImVec2 ts = hp_font->CalcTextSizeA(fs, FLT_MAX, 0.0f, buf);
						float tx = floorf(min_p.x + ((max_p.x - min_p.x) - ts.x) * 0.5f);
						float ty = floorf(arm_bar_y1 + (arm_bar_h - ts.y) * 0.5f);
						draw_text_outline_1px(draw, hp_font, fs, ImVec2(tx, ty), apply_alpha(IM_COL32(255,255,255,255), alpha), apply_alpha(outline_color, alpha), buf);
					}
				}
				float rightX = max_p.x + 4.f;
				float rightY = min_p.y;
				float fs = hp_font ? hp_font->FontSize : 13.f;
				const float line_h = fs + 1.f;
				bool show_hk = (p.armor > 0) && (g_esp_armor || g_esp_armor_flag_force);
				if (g_esp_money && p.money > 0) {
					char buf[32]; snprintf(buf, sizeof(buf), "$%d", p.money);
					ImVec2 pos(rightX, rightY);
					auto fade = [&](ImU32 c)->ImU32 { return apply_alpha(c, alpha); };
					ImU32 colMain = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_money[0], g_esp_color_money[1], g_esp_color_money[2], g_esp_color_money[3]));
					if (g_esp_money_gradient) {
						ImU32 colL = fade(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_money_grad[0], g_esp_color_money_grad[1], g_esp_color_money_grad[2], g_esp_color_money_grad[3])));
						ImU32 colR = fade(colMain);
						draw_text_soft_shadow_gradient(draw, hp_font, fs, pos, colL, colR, buf, g_esp_money_gradient_anim_left, g_esp_money_gradient_anim_right);
					} else {
						draw_text_soft_shadow(draw, hp_font, fs, pos, fade(colMain), buf);
					}
					rightY += line_h;
				}
				if (show_hk && hp_font) {
					ImVec2 pos(rightX, rightY);
					ImU32 baseMain = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_armor_flag[0], g_esp_color_armor_flag[1], g_esp_color_armor_flag[2], g_esp_color_armor_flag[3]));
					auto fade = [&](ImU32 c)->ImU32 { return apply_alpha(c, alpha); };
					if (g_esp_armor_flag_gradient) {
						ImU32 colL = fade(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_armor_flag_grad[0], g_esp_color_armor_flag_grad[1], g_esp_color_armor_flag_grad[2], g_esp_color_armor_flag_grad[3])));
						ImU32 colR = fade(baseMain);
						draw_text_soft_shadow_gradient(draw, hp_font, fs, pos, colL, colR, "HK", g_esp_armor_flag_gradient_anim_left, g_esp_armor_flag_gradient_anim_right);
					} else {
						draw_text_soft_shadow(draw, hp_font, fs, pos, fade(baseMain), "HK");
					}
					rightY += line_h;
				}
				if (g_esp_ping && p.ping >= 0) {
					char buf[32]; snprintf(buf, sizeof(buf), "%dms", p.ping);
					ImVec2 pos(rightX, rightY);
					ImU32 baseMain = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_ping[0], g_esp_color_ping[1], g_esp_color_ping[2], g_esp_color_ping[3]));
					auto fade = [&](ImU32 c)->ImU32 { return apply_alpha(c, alpha); };
					if (g_esp_ping_gradient) {
						ImU32 colL = fade(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_ping_grad[0], g_esp_color_ping_grad[1], g_esp_color_ping_grad[2], g_esp_color_ping_grad[3])));
						ImU32 colR = fade(baseMain);
						draw_text_soft_shadow_gradient(draw, hp_font, fs, pos, colL, colR, buf, g_esp_ping_gradient_anim_left, g_esp_ping_gradient_anim_right);
					} else {
						draw_text_soft_shadow(draw, hp_font, fs, pos, fade(baseMain), buf);
					}
					rightY += line_h;
				}
				if (g_esp_device_enabled && hp_font) {
					auto draw_dev = [&](const char* text, bool prop) {
						if (!prop) return;
						ImVec2 pos(rightX, rightY);
						ImU32 baseMain = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_device[0], g_esp_color_device[1], g_esp_color_device[2], g_esp_color_device[3]));
						auto fade = [&](ImU32 c)->ImU32 { return apply_alpha(c, alpha); };
						ImU32 colL = fade(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_device_grad[0], g_esp_color_device_grad[1], g_esp_color_device_grad[2], g_esp_color_device_grad[3])));
						ImU32 colR = fade(baseMain);
						draw_text_soft_shadow_gradient(draw, hp_font, fs, pos, colL, colR, text, g_esp_device_gradient_anim_left, g_esp_device_gradient_anim_right);
						rightY += line_h;
					};
					// Device flags removed in 1.0.0 (no Photon)
				}
				if (g_esp_switching && hp_font) {
					float sw_a = switching_display_alpha(p.base, now_sec);
					if (sw_a > 0.01f) {
						ImVec2 pos(rightX, rightY);
						float comb = alpha * sw_a;
						ImU32 baseMain = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_switching[0], g_esp_color_switching[1], g_esp_color_switching[2], g_esp_color_switching[3]));
						auto fade = [&](ImU32 c)->ImU32 { return apply_alpha(c, comb); };
						if (g_esp_switching_gradient) {
							ImU32 colL = fade(ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_switching_grad[0], g_esp_color_switching_grad[1], g_esp_color_switching_grad[2], g_esp_color_switching_grad[3])));
							ImU32 colR = fade(baseMain);
							draw_text_soft_shadow_gradient(draw, hp_font, fs, pos, colL, colR, "SWITCHING", g_esp_switching_gradient_anim_left, g_esp_switching_gradient_anim_right);
						} else {
							draw_text_soft_shadow(draw, hp_font, fs, pos, fade(baseMain), "SWITCHING");
						}
						rightY += line_h;
					}
				}
				if (g_esp_weapon && !p.weapon.empty()) {
					ImFont* pixel_font = g_esp_font_hp ? g_esp_font_hp : ImGui::GetFont();
					float name_fs = pixel_font ? pixel_font->FontSize : 10.f;
					ImVec2 name_sz = pixel_font ? pixel_font->CalcTextSizeA(name_fs, FLT_MAX, 0.0f, p.weapon.c_str()) : ImGui::CalcTextSize(p.weapon.c_str());
					float weapon_block_y = floorf(arm_bar_y2 + 2.f);
					float name_x = floorf(box_x + (box_w - name_sz.x) * 0.5f);
					ImU32 text_color_main = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_weapon[0], g_esp_color_weapon[1], g_esp_color_weapon[2], g_esp_color_weapon[3]));
					ImU32 text_color_grad = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_weapon_grad[0], g_esp_color_weapon_grad[1], g_esp_color_weapon_grad[2], g_esp_color_weapon_grad[3]));
					ImU32 weapon_col_main = apply_alpha(text_color_main, alpha);
					ImU32 weapon_col_grad = apply_alpha(text_color_grad, alpha);
					float content_y = weapon_block_y;
					if (g_esp_weapon_text) {
						draw_text_soft_shadow_gradient(draw, pixel_font, name_fs, ImVec2(name_x, content_y),
							weapon_col_grad, weapon_col_main, p.weapon.c_str(), g_esp_weapon_gradient_anim_left, g_esp_weapon_gradient_anim_right);
						content_y += name_sz.y + 1.f;
					}
					const char* icon = weapon_glyph_for_name(p.weapon, p.weapon_skin);
					if (g_esp_weapon_icon && icon && g_esp_font_wicons) {
						float icon_fs = WEAPON_ICON_SIZE_PX;
						ImVec2 icon_sz = g_esp_font_wicons->CalcTextSizeA(icon_fs, FLT_MAX, 0.0f, icon);
						float icon_x = floorf(box_x + (box_w - icon_sz.x) * 0.5f);
						float icon_y = content_y;
						draw_text_soft_shadow_gradient(draw, g_esp_font_wicons, icon_fs, ImVec2(icon_x, icon_y),
							weapon_col_grad, weapon_col_main, icon, g_esp_weapon_gradient_anim_left, g_esp_weapon_gradient_anim_right);
					}
				}
				if (g_esp_name && !p.name.empty()) {
					ImFont* name_font = g_esp_font_hp ? g_esp_font_hp : ImGui::GetFont();
					const float name_fs = name_font ? name_font->FontSize : 10.f;
					ImVec2 name_sz = name_font ? name_font->CalcTextSizeA(name_fs, FLT_MAX, 0.0f, p.name.c_str()) : ImGui::CalcTextSize(p.name.c_str());

					// Avatars + ник, плавно затухающие вместе с Kill Animated
					const float avatarSize = 12.f;
					const float gap = 3.f;
					ImU32 name_color = ImGui::ColorConvertFloat4ToU32(ImVec4(
						g_esp_color_name[0], g_esp_color_name[1], g_esp_color_name[2], g_esp_color_name[3]));
					void* avatar_tex = nullptr;
					if (g_esp_avatar && false)
					{
						auto it_tex = s_avatar_cache.find((uint32_t)0);
						avatar_tex = (it_tex != s_avatar_cache.end()) ? it_tex->second : nullptr;
					}

					if (avatar_tex)
					{
						// Для Kill Animated привязываем аватар и ник к верхней части бокса,
						// чтобы при смерти они не "уезжали" вниз.
						float totalW = avatarSize + gap + name_sz.x;
						float startX = floorf(box_x + (box_w - totalW) * 0.5f);
						// Базовая линия над боксом (как обычный ник)
						float baselineY = floorf(box_y - 4.f);
						float drawY = baselineY - avatarSize;
						ImU32 avatar_col = apply_alpha(IM_COL32(255, 255, 255, 255), alpha);
						draw->AddImageRounded((ImTextureID)avatar_tex,
							ImVec2(startX, drawY),
							ImVec2(startX + avatarSize, drawY + avatarSize),
							ImVec2(0.f, 0.f), ImVec2(1.f, 1.f),
							avatar_col,
							avatarSize * 0.22f);

						ImVec2 pos(floorf(startX + avatarSize + gap), floorf(baselineY - name_sz.y));
						// Ник с опциональным градиентом
						ImU32 colMain = apply_alpha(name_color, alpha);
						if (g_esp_name_gradient) {
							ImU32 colL = apply_alpha(ImGui::ColorConvertFloat4ToU32(ImVec4(
								g_esp_color_name_grad[0], g_esp_color_name_grad[1], g_esp_color_name_grad[2], g_esp_color_name_grad[3])), alpha);
							draw_text_soft_shadow_gradient(draw, name_font, name_fs, pos, colL, colMain, p.name.c_str(), g_esp_name_gradient_anim_left, g_esp_name_gradient_anim_right);
						} else {
							draw_text_soft_shadow(draw, name_font, name_fs, pos, colMain, p.name.c_str());
						}
					}
					else
					{
						float name_x = floorf(box_x + (box_w - name_sz.x) * 0.5f);
						float name_y = floorf(box_y - name_sz.y - 3.f);
						ImVec2 pos(name_x, name_y);
						ImU32 name_color_full = ImGui::ColorConvertFloat4ToU32(ImVec4(
							g_esp_color_name[0], g_esp_color_name[1], g_esp_color_name[2], g_esp_color_name[3]));
						if (g_esp_name_gradient) {
							ImU32 colL = apply_alpha(ImGui::ColorConvertFloat4ToU32(ImVec4(
								g_esp_color_name_grad[0], g_esp_color_name_grad[1], g_esp_color_name_grad[2], g_esp_color_name_grad[3])), alpha);
							ImU32 colR = apply_alpha(name_color_full, alpha);
							draw_text_soft_shadow_gradient(draw, name_font, name_fs, pos, colL, colR, p.name.c_str(), g_esp_name_gradient_anim_left, g_esp_name_gradient_anim_right);
						} else {
							ImU32 colMain = apply_alpha(name_color_full, alpha);
							draw_text_soft_shadow(draw, name_font, name_fs, ImVec2(name_x, name_y), colMain, p.name.c_str());
						}
					}
				}
				if (g_esp_skeleton && p.has_skeleton && (std::abs)(p.skeleton.Neck.position[0]) > 0.01f) {
					PlayerData p_draw = p;
					skeleton_correct_by_hip(p_draw);
					if (p_draw.skeleton.Neck.position[0] != 0 || p_draw.skeleton.Neck.position[1] != 0 || p_draw.skeleton.Neck.position[2] != 0) {
						ImU32 sk_color = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_skeleton[0], g_esp_color_skeleton[1], g_esp_color_skeleton[2], g_esp_color_skeleton[3]));
						render_skeleton_lines(draw, g_view_matrix, p_draw.skeleton, apply_alpha(sk_color, alpha), screen_w, screen_h);
					}
				}
				const bool soul_replaces_chams = g_kill_animated && g_soul_animation && (g_esp_hitbox_outline_fill || g_esp_hitbox_glow);
				if ((g_esp_hitbox_outline_fill || g_esp_hitbox_glow) && !soul_replaces_chams && p.has_skeleton && p.skeleton_data.has_data) {
					PlayerData p_draw = p;
					skeleton_correct_by_hip(p_draw);
					std::vector<glow_vertex> kill_fade_glow;
					float chams_top[4], chams_bottom[4];
					make_animated_gradient_colors(g_esp_color_hitbox_fill, g_esp_color_hitbox_fill_bottom, g_esp_chams_gradient_anim_left, g_esp_chams_gradient_anim_right, chams_top, chams_bottom);
					draw_hitbox_outline_clipper(draw, g_view_matrix, screen_w, screen_h, p_draw, g_esp_hitbox_glow ? &kill_fade_glow : nullptr, alpha, chams_top, chams_bottom);
					if (g_esp_hitbox_glow && !kill_fade_glow.empty())
						s_kill_fade_glow_batches.push_back({ std::move(kill_fade_glow), alpha });
				}
				}
				if (g_soul_animation) {
					uint32_t soul_salt = soul_mix32((uint32_t)p.base, (uint32_t)(it->start_time_sec * 1000000.0));
					draw_soul_particles(draw, g_view_matrix, screen_w, screen_h, p, alpha, elapsed, soul_salt);
				}
				++it;
			}
		}

		// Bullet tracer: линия muzzle -> hit, 1.5 c затухание
		if (g_esp_bullet_tracer) {
			const float tracer_duration = (g_esp_bullet_tracer_duration_sec < 0.1f) ? 0.1f : g_esp_bullet_tracer_duration_sec;
			const float clip_w_min = 0.08f;
			for (auto it = g_bullet_tracers.begin(); it != g_bullet_tracers.end(); ) {
				float age = (float)(now_sec - it->start_time_sec);
				if (age >= tracer_duration) { it = g_bullet_tracers.erase(it); continue; }
				float p0[3] = { it->muzzle[0], it->muzzle[1], it->muzzle[2] };
				float p1[3] = { it->hit[0], it->hit[1], it->hit[2] };
				float w0 = get_clip_w(g_view_matrix, p0[0], p0[1], p0[2]);
				float w1 = get_clip_w(g_view_matrix, p1[0], p1[1], p1[2]);
				if (w0 < clip_w_min && w1 < clip_w_min) { ++it; continue; }
				if (w0 < clip_w_min && std::fabs(w1 - w0) > 1e-6f) {
					float t = (clip_w_min - w0) / (w1 - w0); t = (t < 0.f) ? 0.f : (t > 1.f) ? 1.f : t;
					p0[0] += (p1[0]-p0[0])*t; p0[1] += (p1[1]-p0[1])*t; p0[2] += (p1[2]-p0[2])*t;
				}
				if (w1 < clip_w_min && std::fabs(w1 - w0) > 1e-6f) {
					float t = (clip_w_min - w0) / (w1 - w0); t = (t < 0.f) ? 0.f : (t > 1.f) ? 1.f : t;
					p1[0] = it->muzzle[0] + (it->hit[0]-it->muzzle[0])*t;
					p1[1] = it->muzzle[1] + (it->hit[1]-it->muzzle[1])*t;
					p1[2] = it->muzzle[2] + (it->hit[2]-it->muzzle[2])*t;
				}
				float s1[2], s2[2];
				if (world_to_screen(p0, s1, g_view_matrix, screen_w, screen_h) && world_to_screen(p1, s2, g_view_matrix, screen_w, screen_h)) {
					float a = 1.f - age / tracer_duration;
					if (a > 0.01f) {
						int ai = (int)(255.f * a * g_esp_color_bullet_tracer[3]); if (ai > 255) ai = 255;
						ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_color_bullet_tracer[0], g_esp_color_bullet_tracer[1], g_esp_color_bullet_tracer[2], a * g_esp_color_bullet_tracer[3]));
						draw->AddLine(ImVec2(s1[0], s1[1]), ImVec2(s2[0], s2[1]), col, 2.f);
					}
				}
				++it;
			}
		}
		else {
			g_bullet_tracers.clear();
		}

		// Hit marker: 4 диагональные линии вокруг точки попадания, с плавным затуханием.
		if (g_esp_hit_marker) {
			const float hit_marker_duration = (g_esp_hit_marker_duration_sec < 0.1f) ? 0.1f : g_esp_hit_marker_duration_sec;
			for (auto it = g_hit_markers.begin(); it != g_hit_markers.end(); ) {
				float age = (float)(now_sec - it->start_time_sec);
				if (age >= hit_marker_duration) {
					it = g_hit_markers.erase(it);
					continue;
				}

				float p_hit[3] = { it->hit[0], it->hit[1], it->hit[2] };
				float w_hit = get_clip_w(g_view_matrix, p_hit[0], p_hit[1], p_hit[2]);
				if (w_hit >= 0.08f) {
					float s_hit[2];
					if (world_to_screen(p_hit, s_hit, g_view_matrix, screen_w, screen_h)) {
						float a = 1.f - age / hit_marker_duration;
						if (a > 0.01f) {
							ImU32 col_a = ImGui::ColorConvertFloat4ToU32(ImVec4(
								g_esp_color_hit_marker[0],
								g_esp_color_hit_marker[1],
								g_esp_color_hit_marker[2],
								a * g_esp_color_hit_marker[3]));
							ImU32 col_b = ImGui::ColorConvertFloat4ToU32(ImVec4(
								g_esp_color_hit_marker_grad[0],
								g_esp_color_hit_marker_grad[1],
								g_esp_color_hit_marker_grad[2],
								a * g_esp_color_hit_marker_grad[3]));
							float x = s_hit[0];
							float y = s_hit[1];
							const float gap = 2.0f;
							const float len = 6.0f;
							const float th = 1.6f;
							// Top-left
							draw->AddLine(ImVec2(x - gap - len, y - gap - len), ImVec2(x - gap, y - gap), col_a, th);
							// Top-right
							draw->AddLine(ImVec2(x + gap + len, y - gap - len), ImVec2(x + gap, y - gap), col_b, th);
							// Bottom-left
							draw->AddLine(ImVec2(x - gap - len, y + gap + len), ImVec2(x - gap, y + gap), col_b, th);
							// Bottom-right
							draw->AddLine(ImVec2(x + gap + len, y + gap + len), ImVec2(x + gap, y + gap), col_a, th);
						}
					}
				}

				++it;
			}
		}
		else {
			g_hit_markers.clear();
		}

		// Hit Sparks: быстрый всплеск из точки попадания с градиентом и плавным исчезновением.
		if (g_esp_hit_sparks) {
			for (auto it = g_hit_sparks.begin(); it != g_hit_sparks.end(); ) {
				float age = (float)(now_sec - it->start_time_sec);
				if (age >= it->life_sec) {
					it = g_hit_sparks.erase(it);
					continue;
				}
				float t = age / it->life_sec;
				float fade_in = (age < 0.05f) ? (age / 0.05f) : 1.f;
				float fade_out = 1.f - t;
				float alpha_k = fade_in * fade_out * fade_out;
				if (alpha_k <= 0.004f) {
					++it;
					continue;
				}
				const float gravity = 5.4f;
				float cx = it->origin[0] + it->vel[0] * age;
				float cy = it->origin[1] + it->vel[1] * age - 0.5f * gravity * age * age;
				float cz = it->origin[2] + it->vel[2] * age;
				const float floor_y = it->origin[1] - 1.02f; // ниже примерного уровня ног не рисуем
				if (cy < floor_y) cy = floor_y;
				float prev_dt = 0.028f + 0.030f * (1.f - t);
				float px = cx - it->vel[0] * prev_dt;
				float py = cy - it->vel[1] * prev_dt;
				float pz = cz - it->vel[2] * prev_dt;
				if (py < floor_y) py = floor_y;
				float p0[3] = { px, py, pz };
				float p1[3] = { cx, cy, cz };
				float s0[2], s1[2];
				if (!world_to_screen(p0, s0, g_view_matrix, screen_w, screen_h) || !world_to_screen(p1, s1, g_view_matrix, screen_w, screen_h)) {
					++it;
					continue;
				}
				float w = 1.f - t;
				float cr = g_esp_color_hit_sparks[0] + (g_esp_color_hit_sparks_grad[0] - g_esp_color_hit_sparks[0]) * w;
				float cg = g_esp_color_hit_sparks[1] + (g_esp_color_hit_sparks_grad[1] - g_esp_color_hit_sparks[1]) * w;
				float cb = g_esp_color_hit_sparks[2] + (g_esp_color_hit_sparks_grad[2] - g_esp_color_hit_sparks[2]) * w;
				float ca = (g_esp_color_hit_sparks[3] + (g_esp_color_hit_sparks_grad[3] - g_esp_color_hit_sparks[3]) * w) * alpha_k;
				ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(cr, cg, cb, ca));
				float th = it->thick * (0.45f + 0.55f * (1.f - t));
				draw->AddLine(ImVec2(s0[0], s0[1]), ImVec2(s1[0], s1[1]), col, th);
				++it;
			}
		} else {
			g_hit_sparks.clear();
		}

		// Step circles под ногами — градиентное кольцо
		if (g_esp_circle) {
			for (auto it = g_stepCircles.begin(); it != g_stepCircles.end(); ) {
				float age = (float)(now_sec - it->spawnTime);
				if (age < 0.3f) it->alpha = age / 0.3f;
				else if (age > 1.7f) it->alpha = (2.0f - age) / 0.3f;
				else it->alpha = 1.f;
				if (age >= 2.0f) it = g_stepCircles.erase(it);
				else {
					DrawGroundCircleGradient(draw, g_view_matrix, screen_w, screen_h, it->pos, it->alpha);
					++it;
				}
			}
		} else {
			g_stepCircles.clear();
			g_circleState.clear();
		}

		render_grenade_visuals(draw, screen_w, screen_h, now_sec);
	}

	static bool valid_bone(const float* p)
	{
		if (p[0] == 0.f && p[1] == 0.f && p[2] == 0.f) return false;
		if (!(std::isfinite)(p[0]) || !(std::isfinite)(p[1]) || !(std::isfinite)(p[2])) return false;
		if ((std::abs)(p[0]) > 10000.f || (std::abs)(p[1]) > 10000.f || (std::abs)(p[2]) > 10000.f) return false;
		return true;
	}

	// Рисуем одну ветку скелета полилинией — без рваных стыков и лесенки
	static void draw_skeleton_branch(ImDrawList* draw_list, const float* matrix, const float* const* world_pts, int count, ImU32 color, float screen_w, float screen_h)
	{
		ImVec2 screen_pts[8];
		int n = 0;
		for (int i = 0; i < count && n < 8; i++)
		{
			if (!valid_bone(world_pts[i])) return;
			float s[2];
			if (!world_to_screen(world_pts[i], s, matrix, screen_w, screen_h)) return;
			screen_pts[n++] = ImVec2(s[0], s[1]);
		}
		if (n < 2) return;
		draw_list->AddPolyline(screen_pts, n, color, ImDrawFlags_None, g_skeleton_thickness);
	}

	static void draw_skeleton(ImDrawList* draw_list, const float* matrix, const Skeleton& sk, ImU32 color, float screen_w, float screen_h)
	{
		const float* spine[] = { sk.Neck.position, sk.Spine.position, sk.Hip.position };
		const float* left_arm[] = { sk.Neck.position, sk.LeftUpperarm.position, sk.LeftForearm.position, sk.LeftHand.position };
		const float* right_arm[] = { sk.Neck.position, sk.RightUpperarm.position, sk.RightForearm.position, sk.RightHand.position };
		const float* left_leg[] = { sk.Hip.position, sk.LeftLeg.position, sk.LeftFoot.position };
		const float* right_leg[] = { sk.Hip.position, sk.RightLeg.position, sk.RightFoot.position };

		draw_skeleton_branch(draw_list, matrix, spine, 3, color, screen_w, screen_h);
		draw_skeleton_branch(draw_list, matrix, left_arm, 4, color, screen_w, screen_h);
		draw_skeleton_branch(draw_list, matrix, right_arm, 4, color, screen_w, screen_h);
		draw_skeleton_branch(draw_list, matrix, left_leg, 3, color, screen_w, screen_h);
		draw_skeleton_branch(draw_list, matrix, right_leg, 3, color, screen_w, screen_h);
	}

	void render_skeleton_lines(ImDrawList* d, const float* m, const Skeleton& s, ImU32 c, float w, float h)
	{
		draw_skeleton(d, m, s, c, w, h);
	}

	void get_hitbox_glow_triangles(std::vector<glow_vertex>& out)
	{
		out.swap(s_glow_triangles);
	}

	void get_kill_fade_glow_batches(std::vector<std::pair<std::vector<glow_vertex>, float>>& out)
	{
		out.swap(s_kill_fade_glow_batches);
	}
}
