#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <vector>

#include "esp.h"
#include "imgui.h"
#include "backend/imgui/imgui_internal.h"

#ifdef _MSC_VER
#pragma optimize("", off)
#endif

namespace esp {
	namespace {
		struct GrenadeTrailPoint { float x, y, z; double t; };
		struct FlyingGrenadeTrailState {
			int id = 0;
			float pos[3] = { 0.f, 0.f, 0.f };
			double spawn_sec = 0.0;
			double last_live_sec = 0.0;
			bool matched = false;
			std::deque<GrenadeTrailPoint> points;
		};
		static std::deque<FlyingGrenadeTrailState> g_flying_grenade_states;

		static const float SMOKE_ICON_OFFSET_UP = 22.f;
		static const float SMOKE_ICON_SIZE_PX = 25.f;
		static const float FLYING_GRENADE_ICON_SIZE_PX = 21.f;
		static const int SMOKE_DURATION_MS = 20000;
		static const int MOLOTOV_DURATION_MS = 8000;
		static const float SMOKE_FADE_IN_SEC = 0.38f;
		static const float SMOKE_FADE_OUT_SEC = 0.58f;
		static const float FLYING_FADE_IN_SEC = 0.28f;
		static const float FLYING_FADE_OUT_SEC = 0.45f;

		static uint64_t now_ms_local() { return (uint64_t)GetTickCount64(); }

		static float smoothstep01(float x) {
			if (x <= 0.f) return 0.f;
			if (x >= 1.f) return 1.f;
			return x * x * (3.f - 2.f * x);
		}

		static float flying_vis_alpha(double now_sec, const FlyingGrenadeTrailState& st) {
			float fin = smoothstep01((float)((now_sec - st.spawn_sec) / (double)FLYING_FADE_IN_SEC));
			if (st.matched) return fin;
			return fin * (1.f - smoothstep01((float)((now_sec - st.last_live_sec) / (double)FLYING_FADE_OUT_SEC)));
		}

		static const char* get_weapon_icon_by_id_local(int id) {
			switch (id) {
			case 91: return "j"; // HE
			case 92: return "k"; // Smoke
			case 93: return "i"; // Flash
			case 94: return "l"; // Molotov
			case 95: return "n"; // Thermite/Incendiary
			default: return nullptr;
			}
		}

		static const char* get_grenade_label_by_id(int id) {
			if (id == 92) return "SMOKE";
			if (id == 93) return "FLASH";
			if (id == 91) return "HE";
			if (id == 94) return "MOLOTOV";
			if (id == 95) return "THERMITE";
			return "GRENADE";
		}

		static bool is_smoke_grenade_local(int id) { return id == 92; }

		static uint32_t mix32(uint32_t x) {
			x ^= (x >> 16); x *= 0x7feb352du; x ^= (x >> 15); x *= 0x846ca68bu; x ^= (x >> 16);
			return x;
		}

		static void DrawGrenadeRadiusParticles(ImDrawList* draw_list, const float* mat, float sw, float sh,
			float cx, float cy, float cz, float radius_world, float alpha, const float col_a[4], uint32_t seed_base)
		{
			if (!draw_list || alpha <= 0.01f) return;
			const int particle_count = 120;
			const float t = (float)ImGui::GetTime();
			for (int i = 0; i < particle_count; ++i) {
				uint32_t h = mix32(seed_base ^ ((uint32_t)(i + 1) * 2246822519u + 0x9e3779b9u));
				float u0 = (float)(h & 1023u) / 1023.f;
				float u1 = (float)((h >> 10) & 1023u) / 1023.f;
				float u2 = (float)((h >> 20) & 1023u) / 1023.f;
				float rr = std::sqrt(u0) * radius_world * 0.96f;
				float ang = u1 * 6.28318530718f;
				float wobble = 0.02f * sinf(t * (1.6f + u2 * 1.8f) + u1 * 12.0f);
				float p[3] = {
					cx + (rr + wobble) * cosf(ang),
					cy,
					cz + (rr + wobble) * sinf(ang)
				};
				float s[2];
				if (!world_to_screen(p, s, mat, sw, sh)) continue;
				float r = col_a[0], g = col_a[1], b = col_a[2];
				float a = (0.22f + 0.55f * (1.f - u0)) * alpha * (0.62f + 0.38f * sinf(t * 2.4f + u2 * 8.0f));
				float rad = 0.85f + 1.45f * (1.f - u0);
				ImVec2 p2(s[0], s[1]);
				ImU32 glow_outer = ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a * 0.2f));
				ImU32 glow_mid = ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a * 0.4f));
				ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a));
				draw_list->AddCircleFilled(p2, rad + 3.2f, glow_outer, 14);
				draw_list->AddCircleFilled(p2, rad + 1.55f, glow_mid, 12);
				draw_list->AddCircleFilled(p2, rad, col, 10);
			}
		}
	}

	void render_grenade_visuals(ImDrawList* draw, float screen_w, float screen_h, double now_sec)
	{
		if (!(g_esp_enabled && g_esp_grenades && g_esp_font_weapons)) {
			g_flying_grenade_states.clear();
			return;
		}

		for (auto& gs : g_flying_grenade_states)
			gs.matched = false;

		for (const auto& gd : g_grenades)
		{
			FlyingGrenadeTrailState* st = nullptr;
			float best_d2 = 999999.0f;
			for (auto& gs : g_flying_grenade_states) {
				if (gs.id != gd.id) continue;
				if ((now_sec - gs.last_live_sec) > 0.35) continue;
				float dx = gs.pos[0] - gd.x, dy = gs.pos[1] - gd.y, dz = gs.pos[2] - gd.z;
				float d2 = dx * dx + dy * dy + dz * dz;
				if (d2 < best_d2) { best_d2 = d2; st = &gs; }
			}
			if (!st || best_d2 > 36.0f) {
				FlyingGrenadeTrailState ns{};
				ns.id = gd.id;
				ns.pos[0] = gd.x; ns.pos[1] = gd.y; ns.pos[2] = gd.z;
				ns.spawn_sec = now_sec;
				ns.last_live_sec = now_sec;
				g_flying_grenade_states.push_back(ns);
				st = &g_flying_grenade_states.back();
			}
			st->matched = true;
			st->pos[0] = gd.x; st->pos[1] = gd.y; st->pos[2] = gd.z;
			st->last_live_sec = now_sec;
			float trail_len = g_esp_grenade_trail_length_sec;
			if (trail_len < 0.08f) trail_len = 0.08f;
			if (trail_len > 2.0f) trail_len = 2.0f;
			st->points.push_back({ gd.x, gd.y, gd.z, now_sec });
			while (!st->points.empty() && (now_sec - st->points.front().t) > trail_len) st->points.pop_front();
			while (st->points.size() > 80) st->points.pop_front();
		}

		for (auto it = g_flying_grenade_states.begin(); it != g_flying_grenade_states.end(); ) {
			if (!it->matched && flying_vis_alpha(now_sec, *it) < 0.01f)
				it = g_flying_grenade_states.erase(it);
			else
				++it;
		}
		while (g_flying_grenade_states.size() > 64) g_flying_grenade_states.pop_front();

		for (auto& st : g_flying_grenade_states)
		{
			float vis = flying_vis_alpha(now_sec, st);
			if (vis < 0.02f) continue;

			float trail_len = g_esp_grenade_trail_length_sec;
			if (trail_len < 0.08f) trail_len = 0.08f;
			if (trail_len > 2.0f) trail_len = 2.0f;

			if (g_esp_grenade_trails && st.points.size() >= 2) {
				const float trail_t = (float)ImGui::GetTime();
				const size_t ntrail = st.points.size();
				for (size_t i = 1; i < ntrail; ++i) {
					const auto& a = st.points[i - 1];
					const auto& b = st.points[i];
					float p0[3] = { a.x, a.y, a.z };
					float p1[3] = { b.x, b.y, b.z };
					float s0[2], s1[2];
					if (!world_to_screen(p0, s0, g_view_matrix, screen_w, screen_h) || !world_to_screen(p1, s1, g_view_matrix, screen_w, screen_h))
						continue;
					float k = (float)i / (float)(ntrail - 1);
					double seg_mid_t = 0.5 * (a.t + b.t);
					float age = (float)(now_sec - seg_mid_t);
					float fade = 1.f - smoothstep01(age / (trail_len * 1.02f + 0.001f));
					if (fade < 0.02f) continue;
					float tr = g_esp_grenade_trail_color[0] + (g_esp_grenade_trail_color_grad[0] - g_esp_grenade_trail_color[0]) * k;
					float tg = g_esp_grenade_trail_color[1] + (g_esp_grenade_trail_color_grad[1] - g_esp_grenade_trail_color[1]) * k;
					float tb = g_esp_grenade_trail_color[2] + (g_esp_grenade_trail_color_grad[2] - g_esp_grenade_trail_color[2]) * k;
					float ta_line = g_esp_grenade_trail_color[3] * (0.16f + 0.64f * k) * fade * vis;
					ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(tr, tg, tb, ta_line * 0.95f));
					ImU32 glow = ImGui::ColorConvertFloat4ToU32(ImVec4(tr, tg, tb, ta_line * 0.28f));
					draw->AddLine(ImVec2(s0[0], s0[1]), ImVec2(s1[0], s1[1]), glow, 3.55f);
					draw->AddLine(ImVec2(s0[0], s0[1]), ImVec2(s1[0], s1[1]), col, 1.28f);
					if (g_esp_grenade_trail_particles && ((i + (size_t)st.id * 3u) % 3u) == 1u) {
						float dx = s1[0] - s0[0], dy = s1[1] - s0[1];
						float seg_len = std::sqrt(dx * dx + dy * dy);
						if (seg_len > 2.f) {
							float inv_len = 1.f / seg_len;
							float tx = dx * inv_len, ty = dy * inv_len;
							float nx = -ty, ny = tx;
							uint32_t sh = mix32((uint32_t)(st.id * 83492791u) ^ (uint32_t)(i * 73856093u));
							float u0 = (float)(sh & 1023u) / 1023.f;
							float u1 = (float)((sh >> 10) & 1023u) / 1023.f;
							float u2 = (float)((sh >> 20) & 1023u) / 1023.f;
							float along = 0.38f + 0.24f * u0;
							float base_off = 3.1f + u1 * 4.5f;
							float side = (u2 > 0.5f) ? 1.f : -1.f;
							float drift = sinf(trail_t * 2.15f + (float)i * 0.42f + u1 * 5.f) * 0.85f
								+ cosf(trail_t * 1.65f + u2 * 4.2f) * 0.55f;
							float off_n = side * base_off + sinf(trail_t * 2.85f + (float)i * 0.38f) * 0.55f + drift;
							float px = s0[0] + dx * along + nx * off_n;
							float py = s0[1] + dy * along + ny * off_n;
							float tw = sinf(trail_t * 3.55f + u2 * 11.f) * 0.5f + 0.5f;
							float breathe = 0.82f + 0.18f * sinf(trail_t * 4.35f + (float)i * 0.52f + u0 * 6.283f);
							float pr = (std::min)(tr * (0.9f + 0.14f * tw) + 0.06f, 1.f);
							float pg = (std::min)(tg * (0.9f + 0.14f * tw) + 0.06f, 1.f);
							float pb = (std::min)(tb * (0.9f + 0.14f * tw) + 0.07f, 1.f);
							float pa = ta_line * fade * vis * (0.4f + 0.52f * tw) * breathe * 1.22f;
							ImU32 ph = ImGui::ColorConvertFloat4ToU32(ImVec4(pr, pg, pb, pa * 0.15f));
							ImU32 pm = ImGui::ColorConvertFloat4ToU32(ImVec4(pr, pg, pb, pa * 0.4f));
							ImU32 pc = ImGui::ColorConvertFloat4ToU32(ImVec4(
								(std::min)(pr * 1.05f, 1.f), (std::min)(pg * 1.05f, 1.f), (std::min)(pb * 1.05f, 1.f), pa * 0.97f));
							float r_core = (0.4f + 0.34f * u0) * (0.94f + 0.1f * breathe);
							draw->AddCircleFilled(ImVec2(px, py), r_core + 2.65f, ph, 14);
							draw->AddCircleFilled(ImVec2(px, py), r_core + 0.72f, pm, 12);
							draw->AddCircleFilled(ImVec2(px, py), r_core, pc, 10);
						}
					}
				}
			}

			float pos[3] = { st.pos[0], st.pos[1], st.pos[2] };
			float scr[2];
			if (!world_to_screen(pos, scr, g_view_matrix, screen_w, screen_h)) continue;
			const char* icon = get_weapon_icon_by_id_local(st.id);
			if (!icon) continue;
			float fs = is_smoke_grenade_local(st.id) ? SMOKE_ICON_SIZE_PX : FLYING_GRENADE_ICON_SIZE_PX;
			ImVec2 ts = g_esp_font_weapons->CalcTextSizeA(fs, FLT_MAX, 0.0f, icon);
			float gx = floorf(scr[0] - ts.x * 0.5f);
			float gy = floorf(scr[1] - ts.y * 0.5f);
			ImVec2 center(scr[0], scr[1]);
			const float pulse = (1.f + 0.035f * sinf((float)ImGui::GetTime() * 3.1f + (float)st.id * 0.07f)) * (0.94f + 0.06f * vis);
			const float badge_r = ((std::max)(ts.x, ts.y) * 0.50f + 4.5f) * pulse;
			float ir = g_esp_grenade_icon_color[0], ig = g_esp_grenade_icon_color[1], ib = g_esp_grenade_icon_color[2], ia = g_esp_grenade_icon_color[3] * vis;
			ImU32 badge_fill = ImGui::ColorConvertFloat4ToU32(ImVec4(ir * 0.16f, ig * 0.16f, ib * 0.16f, 0.74f * ia));
			ImU32 badge_outline = ImGui::ColorConvertFloat4ToU32(ImVec4(ir, ig, ib, 0.92f * ia));
			draw->AddCircleFilled(center, badge_r, badge_fill, 26);
			draw->AddCircle(center, badge_r, badge_outline, 26, 1.6f);
			int sa = (int)(255.f * vis); if (sa > 255) sa = 255; if (sa < 0) sa = 0;
			draw->AddText(g_esp_font_weapons, fs, ImVec2(gx + 1.f, gy + 1.f), IM_COL32(0, 0, 0, sa), icon);
			ImU32 icon_a = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_grenade_icon_color[0], g_esp_grenade_icon_color[1], g_esp_grenade_icon_color[2], g_esp_grenade_icon_color[3] * vis));
			ImU32 icon_b = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_grenade_icon_color_grad[0], g_esp_grenade_icon_color_grad[1], g_esp_grenade_icon_color_grad[2], g_esp_grenade_icon_color_grad[3] * 0.65f * vis));
			draw->AddText(g_esp_font_weapons, fs, ImVec2(gx, gy), icon_a, icon);
			draw->AddText(g_esp_font_weapons, fs, ImVec2(gx, gy - 0.5f), icon_b, icon);
		}

		uint64_t t_now = now_ms_local();
		const int circle_segments = 128;
		const float radius_m = (g_esp_smoke_radius_m < 1.f) ? 1.f : (g_esp_smoke_radius_m > 15.f) ? 15.f : g_esp_smoke_radius_m;
		const float max_screen_dist = (float)(std::max)((int)screen_w, (int)screen_h) * 2.5f;
		const float total_sec = (float)SMOKE_DURATION_MS / 1000.f;

		for (const auto& ds : g_deployed_smokes)
		{
			if ((t_now - ds.added_ms) >= SMOKE_DURATION_MS) continue;
			if (!is_smoke_grenade_local(ds.id)) continue;
			float elapsed_sec = (float)(t_now - ds.added_ms) / 1000.f;
			float remaining_sec = (std::max)(0.f, total_sec - elapsed_sec);
			float alpha = 1.f;
			if (elapsed_sec < SMOKE_FADE_IN_SEC) alpha = smoothstep01(elapsed_sec / SMOKE_FADE_IN_SEC);
			else if (remaining_sec < SMOKE_FADE_OUT_SEC) alpha = smoothstep01(remaining_sec / SMOKE_FADE_OUT_SEC);
			float pos_smoke[3] = { ds.x, ds.y, ds.z };
			float center_scr[2];
			if (!world_to_screen(pos_smoke, center_scr, g_view_matrix, screen_w, screen_h)) continue;
			float or_ = g_esp_smoke_circle_outline_color[0], og_ = g_esp_smoke_circle_outline_color[1], ob_ = g_esp_smoke_circle_outline_color[2], oa_ = g_esp_smoke_circle_outline_color[3];
			ImU32 outline_col_u32 = ImGui::ColorConvertFloat4ToU32(ImVec4(or_, og_, ob_, oa_ * alpha));
			const char* label = get_grenade_label_by_id(ds.id);
			float icon_center_y = center_scr[1] - SMOKE_ICON_OFFSET_UP;
			ImFont* label_font = g_esp_font_hp ? g_esp_font_hp : (g_esp_font_name ? g_esp_font_name : ImGui::GetFont());
			if (label && label_font) {
				float label_fs = label_font->FontSize;
				ImVec2 ts = label_font->CalcTextSizeA(label_fs, FLT_MAX, 0.0f, label);
				float ix = floorf(center_scr[0] - ts.x * 0.5f);
				float iy = floorf(icon_center_y - ts.y * 0.5f);
				int ia = (int)(255.f * alpha); if (ia > 255) ia = 255; if (ia < 0) ia = 0;
				draw_soft_shadow_text(draw, label_font, label_fs, ImVec2(ix, iy), IM_COL32(255, 255, 255, ia), label);
			}
			if (g_esp_grenade_show_timer) {
				const float bar_w = 36.f, bar_h = 4.f;
				float bar_x1 = floorf(center_scr[0] - bar_w * 0.5f), bar_y1 = floorf(icon_center_y + 12.f);
				float bar_x2 = bar_x1 + bar_w, bar_y2 = bar_y1 + bar_h;
				float fill_t = (total_sec > 0.f) ? (remaining_sec / total_sec) : 0.f;
				if (fill_t < 0.f) fill_t = 0.f; if (fill_t > 1.f) fill_t = 1.f;
				int ba = (int)(255.f * alpha); if (ba > 255) ba = 255; if (ba < 0) ba = 0;
				draw->AddRect(ImVec2(bar_x1 - 1.f, bar_y1 - 1.f), ImVec2(bar_x2 + 1.f, bar_y2 + 1.f), IM_COL32(0, 0, 0, ba), 0.f, 0, 1.f);
				draw->AddRectFilled(ImVec2(bar_x1, bar_y1), ImVec2(bar_x2, bar_y2), IM_COL32(0, 0, 0, 120));
				if (fill_t > 0.001f) {
					float fx2 = bar_x1 + bar_w * fill_t;
					ImU32 c0 = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_grenade_icon_color[0], g_esp_grenade_icon_color[1], g_esp_grenade_icon_color[2], alpha * g_esp_grenade_icon_color[3]));
					ImU32 c1 = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_grenade_icon_color_grad[0], g_esp_grenade_icon_color_grad[1], g_esp_grenade_icon_color_grad[2], alpha * g_esp_grenade_icon_color_grad[3]));
					draw->AddRectFilledMultiColor(ImVec2(bar_x1, bar_y1), ImVec2(fx2, bar_y2), c0, c1, c1, c0);
				}
				ImFont* pixel_font = g_esp_font_hp ? g_esp_font_hp : (g_esp_font_name ? g_esp_font_name : ImGui::GetFont());
				if (pixel_font) {
					char buf[16]; int len = snprintf(buf, sizeof(buf), "%.1fs", remaining_sec);
					if (len > 0 && len < (int)sizeof(buf)) {
						float tfs = pixel_font->FontSize; ImVec2 tsz = pixel_font->CalcTextSizeA(tfs, FLT_MAX, 0.0f, buf);
						float tx = floorf(center_scr[0] - tsz.x * 0.5f), ty = floorf((center_scr[1] - SMOKE_ICON_OFFSET_UP) + 12.f + 4.f + 2.f);
						draw_soft_shadow_text(draw, pixel_font, tfs, ImVec2(tx, ty), IM_COL32(255, 255, 255, ba), buf);
					}
				}
			}

			if (g_esp_grenade_show_radius) {
				std::vector<ImVec2> screen_pts; std::vector<bool> valid_pts;
				screen_pts.reserve(circle_segments); valid_pts.reserve(circle_segments);
				for (int i = 0; i < circle_segments; i++) {
					float angle = (float)(2.0 * 3.14159265359 * i / circle_segments);
					float pt[3] = { ds.x + radius_m * std::cos(angle), ds.y, ds.z + radius_m * std::sin(angle) };
					float scr[2]; bool ok = world_to_screen(pt, scr, g_view_matrix, screen_w, screen_h);
					bool finite_ = ok && (std::isfinite)(scr[0]) && (std::isfinite)(scr[1]);
					float dx = scr[0] - center_scr[0], dy = scr[1] - center_scr[1];
					bool in_range = finite_ && (dx * dx + dy * dy) <= (max_screen_dist * max_screen_dist);
					bool good = finite_ && in_range;
					screen_pts.push_back(good ? ImVec2(scr[0], scr[1]) : ImVec2(center_scr[0], center_scr[1]));
					valid_pts.push_back(good);
				}
				for (int i = 0; i < circle_segments; i++) {
					if (valid_pts[i]) continue;
					int prev = i, next = i;
					for (int d = 1; d < circle_segments; d++) { prev = (i - d + circle_segments) % circle_segments; if (valid_pts[prev]) break; }
					for (int d = 1; d < circle_segments; d++) { next = (i + d) % circle_segments; if (valid_pts[next]) break; }
					screen_pts[i].x = (screen_pts[prev].x + screen_pts[next].x) * 0.5f;
					screen_pts[i].y = (screen_pts[prev].y + screen_pts[next].y) * 0.5f;
				}
				if (screen_pts.size() >= 3) {
					const float s_inner = 0.75f, s_outer = 1.0f;
					const int n_pts = (int)screen_pts.size();
					ImU32 col_inner = ImGui::ColorConvertFloat4ToU32(ImVec4(or_, og_, ob_, 0.f));
					ImU32 col_outer = ImGui::ColorConvertFloat4ToU32(ImVec4(or_, og_, ob_, 0.38f * alpha));
					const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
					for (int i = 0; i < n_pts; i++) {
						int j = (i + 1) % n_pts;
						ImVec2 o_i(center_scr[0] + (screen_pts[i].x - center_scr[0]) * s_inner, center_scr[1] + (screen_pts[i].y - center_scr[1]) * s_inner);
						ImVec2 o_j(center_scr[0] + (screen_pts[j].x - center_scr[0]) * s_inner, center_scr[1] + (screen_pts[j].y - center_scr[1]) * s_inner);
						ImVec2 u_i(center_scr[0] + (screen_pts[i].x - center_scr[0]) * s_outer, center_scr[1] + (screen_pts[i].y - center_scr[1]) * s_outer);
						ImVec2 u_j(center_scr[0] + (screen_pts[j].x - center_scr[0]) * s_outer, center_scr[1] + (screen_pts[j].y - center_scr[1]) * s_outer);
						draw->PrimReserve(6, 4);
						draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx)); draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx + 1)); draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx + 2));
						draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx)); draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx + 2)); draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx + 3));
						draw->PrimWriteVtx(o_i, uv, col_inner); draw->PrimWriteVtx(o_j, uv, col_inner); draw->PrimWriteVtx(u_j, uv, col_outer); draw->PrimWriteVtx(u_i, uv, col_outer);
					}
					draw->AddPolyline(screen_pts.data(), n_pts, outline_col_u32, ImDrawFlags_Closed, 1.f);
				}
			}
			if (g_esp_grenade_particles) {
				const float colA[4] = { or_, og_, ob_, oa_ };
				uint32_t seed = (uint32_t)ds.id ^ (uint32_t)(ds.added_ms & 0xffffffffu) ^ 0x51f2a9b3u;
				DrawGrenadeRadiusParticles(draw, g_view_matrix, screen_w, screen_h, ds.x, ds.y, ds.z, radius_m, alpha, colA, seed);
			}
		}

		const float radius_molotov = (g_esp_molotov_radius_m < 1.f) ? 1.f : (g_esp_molotov_radius_m > 15.f) ? 15.f : g_esp_molotov_radius_m;
		const float molotov_total_sec = (float)MOLOTOV_DURATION_MS / 1000.f;
		for (const auto& dm : g_deployed_molotovs)
		{
			if ((t_now - dm.added_ms) >= MOLOTOV_DURATION_MS) continue;
			float elapsed_sec = (float)(t_now - dm.added_ms) / 1000.f;
			float remaining_sec = (std::max)(0.f, molotov_total_sec - elapsed_sec);
			float alpha = 1.f;
			if (elapsed_sec < SMOKE_FADE_IN_SEC) alpha = smoothstep01(elapsed_sec / SMOKE_FADE_IN_SEC);
			else if (remaining_sec < SMOKE_FADE_OUT_SEC) alpha = smoothstep01(remaining_sec / SMOKE_FADE_OUT_SEC);
			float pos_mol[3] = { dm.x, dm.y, dm.z };
			float center_scr[2];
			if (!world_to_screen(pos_mol, center_scr, g_view_matrix, screen_w, screen_h)) continue;
			float or_ = g_esp_molotov_circle_outline_color[0], og_ = g_esp_molotov_circle_outline_color[1], ob_ = g_esp_molotov_circle_outline_color[2], oa_ = g_esp_molotov_circle_outline_color[3];
			ImU32 outline_col_u32 = ImGui::ColorConvertFloat4ToU32(ImVec4(or_, og_, ob_, oa_ * alpha));
			const char* label = get_grenade_label_by_id(dm.id);
			float icon_center_y = center_scr[1] - SMOKE_ICON_OFFSET_UP;
			ImFont* label_font = g_esp_font_hp ? g_esp_font_hp : (g_esp_font_name ? g_esp_font_name : ImGui::GetFont());
			if (label && label_font) {
				float label_fs = label_font->FontSize; ImVec2 ts = label_font->CalcTextSizeA(label_fs, FLT_MAX, 0.0f, label);
				float ix = floorf(center_scr[0] - ts.x * 0.5f), iy = floorf(icon_center_y - ts.y * 0.5f);
				int ia = (int)(255.f * alpha); if (ia > 255) ia = 255; if (ia < 0) ia = 0;
				draw_soft_shadow_text(draw, label_font, label_fs, ImVec2(ix, iy), IM_COL32(255, 255, 255, ia), label);
			}
			if (g_esp_grenade_show_timer) {
				const float bar_w = 36.f, bar_h = 4.f;
				float bar_x1 = floorf(center_scr[0] - bar_w * 0.5f), bar_y1 = floorf(icon_center_y + 12.f);
				float bar_x2 = bar_x1 + bar_w, bar_y2 = bar_y1 + bar_h;
				float fill_t = (molotov_total_sec > 0.f) ? (remaining_sec / molotov_total_sec) : 0.f;
				if (fill_t < 0.f) fill_t = 0.f; if (fill_t > 1.f) fill_t = 1.f;
				int ba = (int)(255.f * alpha); if (ba > 255) ba = 255; if (ba < 0) ba = 0;
				draw->AddRect(ImVec2(bar_x1 - 1.f, bar_y1 - 1.f), ImVec2(bar_x2 + 1.f, bar_y2 + 1.f), IM_COL32(0, 0, 0, ba), 0.f, 0, 1.f);
				draw->AddRectFilled(ImVec2(bar_x1, bar_y1), ImVec2(bar_x2, bar_y2), IM_COL32(0, 0, 0, 120));
				if (fill_t > 0.001f) {
					float fx2 = bar_x1 + bar_w * fill_t;
					ImU32 c0 = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_grenade_icon_color[0], g_esp_grenade_icon_color[1], g_esp_grenade_icon_color[2], alpha * g_esp_grenade_icon_color[3]));
					ImU32 c1 = ImGui::ColorConvertFloat4ToU32(ImVec4(g_esp_grenade_icon_color_grad[0], g_esp_grenade_icon_color_grad[1], g_esp_grenade_icon_color_grad[2], alpha * g_esp_grenade_icon_color_grad[3]));
					draw->AddRectFilledMultiColor(ImVec2(bar_x1, bar_y1), ImVec2(fx2, bar_y2), c0, c1, c1, c0);
				}
				ImFont* pixel_font = g_esp_font_hp ? g_esp_font_hp : (g_esp_font_name ? g_esp_font_name : ImGui::GetFont());
				if (pixel_font) {
					char buf[16]; int len = snprintf(buf, sizeof(buf), "%.1fs", remaining_sec);
					if (len > 0 && len < (int)sizeof(buf)) {
						float tfs = pixel_font->FontSize; ImVec2 tsz = pixel_font->CalcTextSizeA(tfs, FLT_MAX, 0.0f, buf);
						float tx = floorf(center_scr[0] - tsz.x * 0.5f), ty = floorf(bar_y2 + 2.f);
						draw_soft_shadow_text(draw, pixel_font, tfs, ImVec2(tx, ty), IM_COL32(255, 255, 255, ba), buf);
					}
				}
			}
			if (g_esp_grenade_show_radius) {
				std::vector<ImVec2> screen_pts; std::vector<bool> valid_pts;
				screen_pts.reserve(circle_segments); valid_pts.reserve(circle_segments);
				for (int i = 0; i < circle_segments; i++) {
					float angle = (float)(2.0 * 3.14159265359 * i / circle_segments);
					float pt[3] = { dm.x + radius_molotov * std::cos(angle), dm.y, dm.z + radius_molotov * std::sin(angle) };
					float scr[2]; bool ok = world_to_screen(pt, scr, g_view_matrix, screen_w, screen_h);
					bool finite_ = ok && (std::isfinite)(scr[0]) && (std::isfinite)(scr[1]);
					float dx = scr[0] - center_scr[0], dy = scr[1] - center_scr[1];
					bool in_range = finite_ && (dx * dx + dy * dy) <= (max_screen_dist * max_screen_dist);
					bool good = finite_ && in_range;
					screen_pts.push_back(good ? ImVec2(scr[0], scr[1]) : ImVec2(center_scr[0], center_scr[1]));
					valid_pts.push_back(good);
				}
				for (int i = 0; i < circle_segments; i++) {
					if (valid_pts[i]) continue;
					int prev = i, next = i;
					for (int d = 1; d < circle_segments; d++) { prev = (i - d + circle_segments) % circle_segments; if (valid_pts[prev]) break; }
					for (int d = 1; d < circle_segments; d++) { next = (i + d) % circle_segments; if (valid_pts[next]) break; }
					screen_pts[i].x = (screen_pts[prev].x + screen_pts[next].x) * 0.5f;
					screen_pts[i].y = (screen_pts[prev].y + screen_pts[next].y) * 0.5f;
				}
				if (screen_pts.size() >= 3) {
					const float s_inner = 0.75f, s_outer = 1.0f; const int n_pts = (int)screen_pts.size();
					ImU32 col_inner = ImGui::ColorConvertFloat4ToU32(ImVec4(or_, og_, ob_, 0.f));
					ImU32 col_outer = ImGui::ColorConvertFloat4ToU32(ImVec4(or_, og_, ob_, 0.38f * alpha));
					const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
					for (int i = 0; i < n_pts; i++) {
						int j = (i + 1) % n_pts;
						ImVec2 o_i(center_scr[0] + (screen_pts[i].x - center_scr[0]) * s_inner, center_scr[1] + (screen_pts[i].y - center_scr[1]) * s_inner);
						ImVec2 o_j(center_scr[0] + (screen_pts[j].x - center_scr[0]) * s_inner, center_scr[1] + (screen_pts[j].y - center_scr[1]) * s_inner);
						ImVec2 u_i(center_scr[0] + (screen_pts[i].x - center_scr[0]) * s_outer, center_scr[1] + (screen_pts[i].y - center_scr[1]) * s_outer);
						ImVec2 u_j(center_scr[0] + (screen_pts[j].x - center_scr[0]) * s_outer, center_scr[1] + (screen_pts[j].y - center_scr[1]) * s_outer);
						draw->PrimReserve(6, 4);
						draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx)); draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx + 1)); draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx + 2));
						draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx)); draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx + 2)); draw->PrimWriteIdx((ImDrawIdx)(draw->_VtxCurrentIdx + 3));
						draw->PrimWriteVtx(o_i, uv, col_inner); draw->PrimWriteVtx(o_j, uv, col_inner); draw->PrimWriteVtx(u_j, uv, col_outer); draw->PrimWriteVtx(u_i, uv, col_outer);
					}
					draw->AddPolyline(screen_pts.data(), n_pts, outline_col_u32, ImDrawFlags_Closed, 1.f);
				}
			}
			if (g_esp_grenade_particles) {
				const float colA[4] = { or_, og_, ob_, oa_ };
				uint32_t seed = (uint32_t)dm.id ^ (uint32_t)(dm.added_ms & 0xffffffffu) ^ 0xa7c31217u;
				DrawGrenadeRadiusParticles(draw, g_view_matrix, screen_w, screen_h, dm.x, dm.y, dm.z, radius_molotov, alpha, colA, seed);
			}
		}
	}
}

#ifdef _MSC_VER
#pragma optimize("", on)
#endif

