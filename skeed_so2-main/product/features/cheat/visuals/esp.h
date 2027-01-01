#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include <unordered_map>
#include "imgui.h"
#include "glow_shader.h"

struct ImDrawList;
struct ImVec2;
struct ImFont;

namespace mem
{
	class Memory;
}

namespace esp
{
	struct Transform {
		
		float position[3];
		float rot[4];
	};

	struct Skeleton {
		Transform Head;
		Transform Neck;
		Transform Spine;
		Transform LeftShoulder;
		Transform LeftUpperarm;
		Transform LeftForearm;
		Transform LeftHand;
		Transform RightShoulder;
		Transform RightUpperarm;
		Transform RightForearm;
		Transform RightHand;
		Transform Hip;
		Transform LeftUpLeg;
		Transform LeftLeg;
		Transform LeftFoot;
		Transform LeftToeBase;
		Transform RightUpLeg;
		Transform RightLeg;
		Transform RightFoot;
		Transform RightToeBase;
	};

	static const int ESP_MAX_BONE_COUNT = 64;
	static const int ESP_MAX_HITBOX_COUNT = 32;

	struct Vec3 { float x, y, z; };
	struct Quat { float x, y, z, w; };

	struct SkeletonData {
		bool has_data = false;
		float bones[ESP_MAX_BONE_COUNT][3];
		Quat boneRotations[ESP_MAX_BONE_COUNT];
		bool valid[ESP_MAX_BONE_COUNT];
	};

	struct Hitbox {
		int bone;
		int type;
		Vec3 center;
		Vec3 size;
		int direction;
		bool valid;
	};

	struct HitboxData {
		bool has_data = false;
		int count = 0;
		Hitbox hitboxes[ESP_MAX_HITBOX_COUNT];
	};

	struct PlayerData
	{
		std::string name;
		int health = -1;
		int armor = -1;
		int money = -1;
		int ping = -1;
		uint8_t actor_id = 0;
		std::string weapon;
		int weapon_skin = 0;        // qjf WeaponMetaData.SkinId (enum ly) — picks the knife icon
		uint64_t base = 0;
		float x = 0.f, y = 0.f, z = 0.f;
		uint8_t team = 0;
		bool is_valid = false;
		Skeleton skeleton = {};
		SkeletonData skeleton_data = {};
		bool has_skeleton = false;  // set by get_skeleton_bones
		uint8_t vis_flags[6] = {};  // qdp +0x08..+0x0D (oxov, odxo, nkgh, mqpa, lwxt, ldgm) — under research
		bool visible = true;        // line of sight camera → head/chest/hip through the map's obstruction boxes
	};

	// Visible check (Axlebolt.Obstruction boxes)
	extern bool g_esp_vis_check;
	extern float g_esp_color_invisible[4];
	extern bool g_aim_vis_check;
	extern int g_vis_box_count; // 0 = obstruction set not found yet
	extern int g_vis_stage;     // search progress: 1 name string, 2 class, 3 instance
	extern int g_vis_strings, g_vis_passes;
	extern float g_vis_progress;
	extern float g_aim_px_per_deg[2]; // learned mouse pixels per degree (yaw, pitch)
	void render_obstruction_debug(ImDrawList* draw, float screen_w, float screen_h);

	// Cached pointers (updated by find_client_world)
	extern uint64_t g_client_world;
	extern uint64_t g_local_player;
	extern uint8_t  g_local_actor_id;
	extern uint8_t  g_local_team;

	// View matrix (updated by update_view_matrix)
	extern float g_view_matrix[16];
	extern bool g_matrix_valid;

	// Player list (updated by update_players)
	extern std::vector<PlayerData> g_players;

	struct GrenadeData {
		float x = 0.f, y = 0.f, z = 0.f;
		int id = 0;
	};
	extern std::vector<GrenadeData> g_grenades;
	// g_grenade_manager removed in 1.0.0 — grenades are net objects

	// Костыль: место где граната "пропала" (вылетела из списка); рисуем радиус только для смока (по id)
	struct DeployedSmokeData {
		float x = 0.f, y = 0.f, z = 0.f;
		uint64_t added_ms = 0;
		int id = 0; // id гранаты, чтобы рисовать только смок
	};
	extern std::vector<DeployedSmokeData> g_deployed_smokes;
	// Молотов (id 94, 95): тот же радиус что смок, 8 сек, свой цвет
	struct DeployedMolotovData {
		float x = 0.f, y = 0.f, z = 0.f;
		uint64_t added_ms = 0;
		int id = 0;
	};
	extern std::vector<DeployedMolotovData> g_deployed_molotovs;

	// Enable/disable ESP drawing
	extern bool g_esp_enabled;
	// Per-element toggles
	extern bool g_esp_box;
	extern bool g_esp_hp;
	extern bool g_esp_name;
	extern bool g_esp_skeleton;
	extern float g_esp_color_skeleton[4];
	extern bool g_esp_hitbox_outline_fill;
	extern float g_esp_color_hitbox_fill[4];
	extern float g_esp_color_hitbox_fill_bottom[4];
	extern bool g_esp_chams_gradient_anim_left;
	extern bool g_esp_chams_gradient_anim_right;
	extern bool g_esp_hitbox_glow;
	extern float g_esp_glow_color[4];
	extern float g_esp_glow_color_bottom[4];
	extern bool g_esp_glow_gradient_anim_left;
	extern bool g_esp_glow_gradient_anim_right;
	extern float g_esp_glow_radius;

	extern bool g_esp_weapon;
	extern bool g_esp_weapon_icon;
	extern bool g_esp_weapon_text;
	extern bool g_esp_armor;
	extern bool g_esp_avatar;
	extern bool g_esp_grenades;
	extern bool g_esp_grenade_show_timer;
	extern bool g_esp_grenade_show_radius;
	extern bool g_esp_grenade_particles;
	extern bool g_esp_grenade_trails;
	extern bool g_esp_grenade_trail_particles;
	extern float g_esp_grenade_trail_length_sec;
	extern float g_esp_grenade_trail_color[4];
	extern float g_esp_grenade_trail_color_grad[4];
	// Смок: радиус, цвет, обводка, свечение, сглаживание, смещение свечения
	extern float g_esp_smoke_radius_m;
	extern float g_esp_smoke_circle_outline_color[4];
	extern float g_esp_molotov_circle_outline_color[4];
	extern float g_esp_grenade_icon_color[4];
	extern float g_esp_grenade_icon_color_grad[4];
	extern float g_esp_molotov_radius_m;
	// Colors RGBA 0..1 (float[4] for ImGui::ColorEdit4)
	extern float g_esp_color_box[4];
	extern float g_esp_color_box_grad[4];
	extern bool g_esp_box_gradient_anim_left;
	extern bool g_esp_box_gradient_anim_right;
	extern float g_esp_color_name[4];
	extern float g_esp_color_hp_full[4];
	extern float g_esp_color_hp_low[4];
	extern float g_esp_color_armor[4];
	extern float g_esp_color_armor_low[4];
	extern float g_esp_color_weapon[4];
	extern float g_esp_color_weapon_grad[4];

	// Gradient / текст для баров HP и Armor (как в external)
	extern bool g_esp_hp_gradient;
	extern bool g_esp_hp_show_text;
	extern bool g_esp_armor_gradient;
	extern bool g_esp_armor_show_text;
	// Glow под HP/Armor барами
	extern bool g_esp_hp_glow;
	extern bool g_esp_armor_glow;
	// Градиентный glow для HP/Armor (по цветам бара)
	extern bool g_esp_hp_glow_gradient;
	extern bool g_esp_armor_glow_gradient;

	// Visual extras (ported from external FloweringMenu)
	extern bool g_esp_corner_box;
	extern bool g_esp_filled;
	extern bool g_esp_snaplines_top;
	extern bool g_esp_snaplines_bottom;
	extern bool g_esp_circle;
	extern bool g_esp_oof_arrows;
	extern bool g_esp_money;
	extern bool g_esp_ping;
	extern bool g_esp_name_gradient;
	extern bool g_esp_name_gradient_anim_left;
	extern bool g_esp_name_gradient_anim_right;
	extern bool g_esp_money_gradient;
	extern bool g_esp_ping_gradient;
	// Плавная анимация градиента влево-вправо (только если включён Gradient)
	extern bool g_esp_weapon_gradient_anim_left;
	extern bool g_esp_weapon_gradient_anim_right;
	extern bool g_esp_weapon_glow;
	extern bool g_esp_weapon_glow_gradient;
	extern bool g_esp_name_glow;
	extern bool g_esp_name_glow_gradient;
	extern bool g_esp_armor_flag_glow;
	extern bool g_esp_armor_flag_glow_gradient;
	extern bool g_esp_money_glow;
	extern bool g_esp_money_glow_gradient;
	extern bool g_esp_ping_glow;
	extern bool g_esp_ping_glow_gradient;
	extern bool g_esp_money_gradient_anim_left;
	extern bool g_esp_money_gradient_anim_right;
	extern bool g_esp_ping_gradient_anim_left;
	extern bool g_esp_ping_gradient_anim_right;
	extern bool g_esp_bullet_tracer;
	extern bool g_esp_hit_marker;
	extern bool g_esp_hit_sparks;
	extern bool g_esp_kill_sound;
	extern float g_esp_kill_sound_volume;
	extern int g_esp_kill_sound_index;
	extern float g_esp_bullet_tracer_duration_sec;
	extern float g_esp_hit_marker_duration_sec;
	extern float g_esp_hit_sparks_duration_sec;
	extern int g_esp_hit_sparks_count;
	extern float g_esp_hit_sparks_spread;
	extern float g_esp_color_snaplines[4];
	extern float g_esp_color_circle[4];
	extern float g_esp_color_arrows[4];
	extern float g_esp_color_money[4];
	extern float g_esp_color_ping[4];
	extern float g_esp_color_money_grad[4];
	extern float g_esp_color_ping_grad[4];
	extern float g_esp_color_name_grad[4];
	extern bool  g_esp_armor_flag_gradient;
	extern bool g_esp_armor_flag_gradient_anim_left;
	extern bool g_esp_armor_flag_gradient_anim_right;
	extern float g_esp_color_armor_flag[4];
	extern float g_esp_color_armor_flag_grad[4];
	extern float g_esp_color_bullet_tracer[4];
	extern float g_esp_color_hit_marker[4];
	extern float g_esp_color_hit_marker_grad[4];
	extern float g_esp_color_hit_sparks[4];
	extern float g_esp_color_hit_sparks_grad[4];
	// Armor flag всегда показывать HK при наличии брони (независимо от чекбокса Armor)
	extern bool g_esp_armor_flag_force;
	// Device flags (ANDROID / IOS / HUAWEI) after ping; Photon keys pidev / dcdev / sidev
	extern bool g_esp_device_enabled;
	extern bool g_esp_device_gradient_anim_left;
	extern bool g_esp_device_gradient_anim_right;
	extern float g_esp_color_device[4];
	extern float g_esp_color_device_grad[4];
	// Флаг SWITCHING: враг в анимации смены оружия (время зависит от типа оружия)
	extern bool g_esp_switching;
	extern bool g_esp_switching_gradient;
	extern bool g_esp_switching_gradient_anim_left;
	extern bool g_esp_switching_gradient_anim_right;
	extern float g_esp_color_switching[4];
	extern float g_esp_color_switching_grad[4];
	// После убийства плавное затухание ESP по телу 1.5с
	extern bool g_kill_animated;
	extern float g_kill_fade_duration_sec;
	// Soul Animation: частицы-призрак по хитбоксам вместо chams/glow при Kill Animated
	extern bool g_soul_animation;
	extern bool g_soul_gradient;
	extern bool g_soul_gradient_anim_left;
	extern bool g_soul_gradient_anim_right;
	extern float g_soul_color_top[4];
	extern float g_soul_color_bottom[4];
	extern float g_soul_appear_delay_sec;
	extern float g_soul_lifetime_sec;
	// Плавное появление ESP при спавне и плавный свап текста/иконки оружия
	extern bool g_esp_smooth_elements;

	// Регистрация выстрела для bullet tracer (точка попадания в мире)
	void register_shot_for_tracer(float hit_x, float hit_y, float hit_z, uint64_t target_base);

	// Fonts (set from overlay): Verdana 12 for names, pixel for HP, Weapons for weapon icons
	extern ImFont* g_esp_font_name;
	extern ImFont* g_esp_font_hp;
	extern ImFont* g_esp_font_weapons;
	extern ImFont* g_esp_font_wicons; // so2 standoff2-weapon-icons.ttf, glyphs by raw WeaponId

	// Find ClientWorld via heap scan, update g_*. Call once per match.
	bool find_client_world(mem::Memory* mem, size_t unity_base);
	// Verify ClientWorld is still valid; re-scan if not.
	void refresh_client_world(mem::Memory* mem, size_t unity_base);
	void render_debug(ImDrawList* draw);
	extern bool g_esp_debug;

	// Aim research (read-only)
	struct AimProbe
	{
		bool valid = false;
		uint64_t eir = 0, owv = 0;
		float q1[4] = {}, q2[4] = {};
		float q1_yaw = 0, q1_pitch = 0, q2_yaw = 0, q2_pitch = 0;
		float cam_yaw = 0, cam_pitch = 0;
		float owv_raw[12] = {}; // owv +0x08 .. +0x34
	};
	extern AimProbe g_aim_probe;
	void update_aim_probe(mem::Memory* mem);

	extern bool g_aim_enabled;
	extern int g_aim_key;
	extern float g_aim_fov;
	extern float g_aim_smooth;
	extern int g_aim_bone;
	extern bool g_aim_draw_fov;
	extern uint64_t g_aim_target;
	void update_aimbot(mem::Memory* mem);
	void render_aim_fov(ImDrawList* draw, float screen_w, float screen_h);

	// Update view matrix from local_player. Call when memory ready.
	void update_view_matrix(mem::Memory* mem, size_t unity_base);

	// Update g_players from cached_dict; filter by local_team. Call when memory ready.
	void update_players(mem::Memory* mem, size_t unity_base);

	// Update g_grenades from grenade manager. Call when memory ready.
	void update_grenades(mem::Memory* mem);

	// Read skeleton bones for a player. Fills out_skeleton and out_skeleton_data. Returns true if at least head/neck valid.
	bool get_skeleton_bones(mem::Memory* mem, uint64_t player_base, Skeleton& out_skeleton, SkeletonData& out_skeleton_data);

	// Internal: world_to_screen and skeleton drawing (used by render and skeleton code).
	bool world_to_screen(const float* pos, float* out, const float* matrix, float width, float height);
	void render_skeleton_lines(ImDrawList* draw_list, const float* matrix, const Skeleton& sk, ImU32 color, float screen_w, float screen_h);

	// Draw ESP (boxes, names, health, skeleton) to ImGui background draw list. Call after update_*.
	void render(ImDrawList* draw, float screen_w, float screen_h);
	// Internal split unit: grenade visuals renderer (moved out of esp.cpp for compiler stability).
	void render_grenade_visuals(ImDrawList* draw, float screen_w, float screen_h, double now_sec);
	/// Как weapon text / флаги: мягкая тень + текст.
	void draw_soft_shadow_text(ImDrawList* draw, ImFont* font, float font_size, ImVec2 pos, ImU32 text_col, const char* text);

	// Glow: fill out with silhouette triangles (3 vertices per triangle, screen coords). Call after render().
	void get_hitbox_glow_triangles(std::vector<glow_vertex>& out);
	// Kill-fade glow: batches of (triangles, alpha) for fading corpses. Call after get_hitbox_glow_triangles and draw each with glow_shader::render(..., batch_alpha).
	void get_kill_fade_glow_batches(std::vector<std::pair<std::vector<glow_vertex>, float>>& out);
}
