#include "core.hpp"
#include "../tabs.hpp"

#include "../../elem/elem.hpp"
#include "../../popups/popups.hpp"
#include "../../themes/themes.hpp"

#include "imgui.h"
#include "imgui_internal.h"
#include "ui/binder/binder.hpp"
#include "fonts/include/font_awesome/font_awesome.hpp"

#include "features/cheat/esp.h"
#include "render/menu.h"
#include "render/kill_sound.h"

using namespace ImGui;
using namespace alice;
using namespace getero;

static void esp_popup_gradient_anim_lr( bool& anim_left, bool& anim_right )
{
    PopupEntries::toggle( std::nullopt, "Left Animated", &anim_left );
    if ( anim_left )
        anim_right = false;
    PopupEntries::toggle( std::nullopt, "Right Animated", &anim_right );
    if ( anim_right )
        anim_left = false;
}

// ─── Entities ────────────────────────────────────────────────

void alice::tabs::callVisual( int child )
{
    if ( child == 1 )
    {
        static CPopup pop_hp( 170, "Health", std::nullopt );
        static CPopup pop_arm( 170, "Armor", std::nullopt );
        static CPopup pop_af( 170, "Armor Flag", std::nullopt );
        static CPopup pop_nick( 170, "Nicknames", std::nullopt );
        static CPopup pop_money( 170, "Money", std::nullopt );
        static CPopup pop_ping( 170, "Ping", std::nullopt );
        static CPopup pop_wpn( 170, "Weapon", std::nullopt );
        static CPopup pop_chams( 180, "Chams", std::nullopt );
        static CPopup pop_glow( 170, "Glow", std::nullopt );

        CUIElements::toggle( ElemType::Begin, "Health##ent_hp", &esp::g_esp_hp,
            { (ImVec4*)esp::g_esp_color_hp_full, (ImVec4*)esp::g_esp_color_hp_low },
            std::make_pair( &pop_hp, [&]( ) {
                if ( pop_hp.begin( ) )
                {
                    PopupEntries::toggle( std::nullopt, "Glow Gradient", &esp::g_esp_hp_glow_gradient );
                    PopupEntries::toggle( std::nullopt, "Text", &esp::g_esp_hp_show_text );
                    PopupEntries::toggle( std::nullopt, "Glow", &esp::g_esp_hp_glow );
                    pop_hp.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Armor##ent_arm", &esp::g_esp_armor,
            { (ImVec4*)esp::g_esp_color_armor, (ImVec4*)esp::g_esp_color_armor_low },
            std::make_pair( &pop_arm, [&]( ) {
                if ( pop_arm.begin( ) )
                {
                    PopupEntries::toggle( std::nullopt, "Glow Gradient", &esp::g_esp_armor_glow_gradient );
                    PopupEntries::toggle( std::nullopt, "Text", &esp::g_esp_armor_show_text );
                    PopupEntries::toggle( std::nullopt, "Glow", &esp::g_esp_armor_glow );
                    pop_arm.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Armor Flag##ent_af", &esp::g_esp_armor_flag_force,
            { (ImVec4*)esp::g_esp_color_armor_flag, (ImVec4*)esp::g_esp_color_armor_flag_grad },
            std::make_pair( &pop_af, [&]( ) {
                if ( pop_af.begin( ) )
                {
                    esp_popup_gradient_anim_lr( esp::g_esp_armor_flag_gradient_anim_left, esp::g_esp_armor_flag_gradient_anim_right );
                    pop_af.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Nicknames##ent_nick", &esp::g_esp_name,
            { (ImVec4*)esp::g_esp_color_name, (ImVec4*)esp::g_esp_color_name_grad },
            std::make_pair( &pop_nick, [&]( ) {
                if ( pop_nick.begin( ) )
                {
                    esp_popup_gradient_anim_lr( esp::g_esp_name_gradient_anim_left, esp::g_esp_name_gradient_anim_right );
                    pop_nick.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Avatars##ent_av", &esp::g_esp_avatar );

        CUIElements::toggle( ElemType::Middle, "Money##ent_mon", &esp::g_esp_money,
            { (ImVec4*)esp::g_esp_color_money, (ImVec4*)esp::g_esp_color_money_grad },
            std::make_pair( &pop_money, [&]( ) {
                if ( pop_money.begin( ) )
                {
                    esp_popup_gradient_anim_lr( esp::g_esp_money_gradient_anim_left, esp::g_esp_money_gradient_anim_right );
                    pop_money.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Ping##ent_png", &esp::g_esp_ping,
            { (ImVec4*)esp::g_esp_color_ping, (ImVec4*)esp::g_esp_color_ping_grad },
            std::make_pair( &pop_ping, [&]( ) {
                if ( pop_ping.begin( ) )
                {
                    esp_popup_gradient_anim_lr( esp::g_esp_ping_gradient_anim_left, esp::g_esp_ping_gradient_anim_right );
                    pop_ping.end( );
                }
            } ) );

        static CPopup pop_dev( 170, "Device", std::nullopt );
        CUIElements::toggle( ElemType::Middle, "Device##ent_dev", &esp::g_esp_device_enabled,
            { (ImVec4*)esp::g_esp_color_device, (ImVec4*)esp::g_esp_color_device_grad },
            std::make_pair( &pop_dev, [&]( ) {
                if ( pop_dev.begin( ) )
                {
                    esp_popup_gradient_anim_lr( esp::g_esp_device_gradient_anim_left, esp::g_esp_device_gradient_anim_right );
                    pop_dev.end( );
                }
            } ) );

        static CPopup pop_switching( 170, "Switching", std::nullopt );
        CUIElements::toggle( ElemType::Middle, "Switching##ent_sw", &esp::g_esp_switching,
            { (ImVec4*)esp::g_esp_color_switching, (ImVec4*)esp::g_esp_color_switching_grad },
            std::make_pair( &pop_switching, [&]( ) {
                if ( pop_switching.begin( ) )
                {
                    esp_popup_gradient_anim_lr( esp::g_esp_switching_gradient_anim_left, esp::g_esp_switching_gradient_anim_right );
                    pop_switching.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Weapon##ent_wpn", &esp::g_esp_weapon,
            { (ImVec4*)esp::g_esp_color_weapon, (ImVec4*)esp::g_esp_color_weapon_grad },
            std::make_pair( &pop_wpn, [&]( ) {
                if ( pop_wpn.begin( ) )
                {
                    PopupEntries::toggle( std::nullopt, "Icon", &esp::g_esp_weapon_icon );
                    PopupEntries::toggle( std::nullopt, "Text", &esp::g_esp_weapon_text );
                    esp_popup_gradient_anim_lr( esp::g_esp_weapon_gradient_anim_left, esp::g_esp_weapon_gradient_anim_right );
                    pop_wpn.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Skeleton##ent_skel", &esp::g_esp_skeleton,
            { (ImVec4*)esp::g_esp_color_skeleton } );

        CUIElements::toggle( ElemType::Middle, "Chams##ent_chams", &esp::g_esp_hitbox_outline_fill,
            { (ImVec4*)esp::g_esp_color_hitbox_fill, (ImVec4*)esp::g_esp_color_hitbox_fill_bottom },
            std::make_pair( &pop_chams, [&]( ) {
                if ( pop_chams.begin( ) )
                {
                    esp_popup_gradient_anim_lr( esp::g_esp_chams_gradient_anim_left, esp::g_esp_chams_gradient_anim_right );
                    pop_chams.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::End, "Glow##ent_glow", &esp::g_esp_hitbox_glow,
            { (ImVec4*)esp::g_esp_glow_color, (ImVec4*)esp::g_esp_glow_color_bottom },
            std::make_pair( &pop_glow, [&]( ) {
                if ( pop_glow.begin( ) )
                {
                    esp_popup_gradient_anim_lr( esp::g_esp_glow_gradient_anim_left, esp::g_esp_glow_gradient_anim_right );
                    pop_glow.end( );
                }
            } ) );
    }
    else if ( child == 2 )
    {
        static CPopup pop_box( 170, "Box", std::nullopt );
        static CPopup pop_snap( 170, "Snaplines", std::nullopt );
        static CPopup pop_tracer( 170, "Bullet Tracer", std::nullopt );
        static CPopup pop_hitmarker( 170, "Hit Marker", std::nullopt );
        static CPopup pop_hitsparks( 180, "Hit Sparks", std::nullopt );
        static CPopup pop_killsound( 220, "Kill Sound", std::nullopt );
        static CPopup pop_soul( 190, "Soul Animation", std::nullopt );
        static CPopup pop_death( 170, "Death Animation", std::nullopt );
        auto draw_fade_controls = []( float* duration ) {
            if ( !duration ) return;
            PopupEntries::sliderFloat( std::nullopt, "Fade Speed", duration, 0.1f, 4.0f );
            PopupEntries::separator( );
            if ( PopupEntries::button( std::nullopt, "1.0s" ) ) *duration = 1.0f;
            if ( PopupEntries::button( std::nullopt, "1.5s" ) ) *duration = 1.5f;
            if ( PopupEntries::button( std::nullopt, "2.0s" ) ) *duration = 2.0f;
            if ( PopupEntries::button( std::nullopt, "2.5s" ) ) *duration = 2.5f;
        };
        CUIElements::toggle( ElemType::Begin, "Box##ent2_box", &esp::g_esp_box,
            { (ImVec4*)esp::g_esp_color_box, (ImVec4*)esp::g_esp_color_box_grad },
            std::make_pair( &pop_box, [&]( ) {
                if ( pop_box.begin( ) )
                {
                    esp_popup_gradient_anim_lr( esp::g_esp_box_gradient_anim_left, esp::g_esp_box_gradient_anim_right );
                    pop_box.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Corner Box##ent2_corner", &esp::g_esp_corner_box );

        CUIElements::toggle( ElemType::Middle, "Filled Box##ent2_fill", &esp::g_esp_filled,
            { (ImVec4*)esp::g_esp_color_hitbox_fill } );

        CUIElements::toggle( ElemType::Middle, "Snaplines##ent2_snap", &esp::g_esp_snaplines_top,
            { (ImVec4*)esp::g_esp_color_snaplines },
            std::make_pair( &pop_snap, [&]( ) {
                if ( pop_snap.begin( ) )
                {
                    PopupEntries::toggle( std::nullopt, "Top", &esp::g_esp_snaplines_top );
                    PopupEntries::toggle( std::nullopt, "Bottom", &esp::g_esp_snaplines_bottom );
                    pop_snap.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Step Circle##ent2_circle", &esp::g_esp_circle,
            { (ImVec4*)esp::g_esp_color_circle } );

        CUIElements::toggle( ElemType::Middle, "Arrows##ent2_arrows", &esp::g_esp_oof_arrows,
            { (ImVec4*)esp::g_esp_color_arrows } );

        CUIElements::toggle( ElemType::Middle, "Bullet Tracer##ent2_tracer", &esp::g_esp_bullet_tracer,
            { (ImVec4*)esp::g_esp_color_bullet_tracer },
            std::make_pair( &pop_tracer, [&]( ) {
                if ( pop_tracer.begin( ) )
                {
                    draw_fade_controls( &esp::g_esp_bullet_tracer_duration_sec );
                    pop_tracer.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Smooth Elements##ent2_smooth", &esp::g_esp_smooth_elements );

        CUIElements::toggle( ElemType::Middle, "Hit Marker##ent2_hitmarker", &esp::g_esp_hit_marker,
            { (ImVec4*)esp::g_esp_color_hit_marker, (ImVec4*)esp::g_esp_color_hit_marker_grad },
            std::make_pair( &pop_hitmarker, [&]( ) {
                if ( pop_hitmarker.begin( ) )
                {
                    draw_fade_controls( &esp::g_esp_hit_marker_duration_sec );
                    pop_hitmarker.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Hit Sparks##ent2_hitsparks", &esp::g_esp_hit_sparks,
            { (ImVec4*)esp::g_esp_color_hit_sparks, (ImVec4*)esp::g_esp_color_hit_sparks_grad },
            std::make_pair( &pop_hitsparks, [&]( ) {
                if ( pop_hitsparks.begin( ) )
                {
                    PopupEntries::sliderFloat( std::nullopt, "Speed", &esp::g_esp_hit_sparks_duration_sec, 0.15f, 2.00f );
                    PopupEntries::sliderInt( std::nullopt, "Count", &esp::g_esp_hit_sparks_count, 4, 80 );
                    PopupEntries::sliderFloat( std::nullopt, "Spread", &esp::g_esp_hit_sparks_spread, 0.10f, 2.00f );
                    pop_hitsparks.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Kill Sound##ent2_killsnd", &esp::g_esp_kill_sound, { },
            std::make_pair( &pop_killsound, [&]( ) {
                if ( pop_killsound.begin( ) )
                {
                    static std::vector< KillSoundItem > kill_items;
                    kill_sound::scan_folder( kill_items );
                    if ( !kill_items.empty( ) )
                    {
                        if ( esp::g_esp_kill_sound_index < 0 || esp::g_esp_kill_sound_index >= (int)kill_items.size( ) )
                            esp::g_esp_kill_sound_index = 0;
                    }
                    float vol_pct = esp::g_esp_kill_sound_volume * 100.f;
                    PopupEntries::sliderFloat( std::nullopt, "Volume %", &vol_pct, 0.f, 100.f );
                    esp::g_esp_kill_sound_volume = vol_pct / 100.f;
                    if ( esp::g_esp_kill_sound_volume < 0.f ) esp::g_esp_kill_sound_volume = 0.f;
                    if ( esp::g_esp_kill_sound_volume > 1.f ) esp::g_esp_kill_sound_volume = 1.f;
                    PopupEntries::separator( );
                    if ( !kill_items.empty( ) )
                    {
                        PushStyleColor( ImGuiCol_ChildBg, Color( CThemes::current.popup.colors.background ).modulate( ).Value );
                        BeginChild( "##killsnd_list", ImVec2( 0, 140 ), ImGuiChildFlags_None, ImGuiWindowFlags_AlwaysVerticalScrollbar );
                        ImGuiListClipper clipper;
                        clipper.Begin( (int)kill_items.size( ) );
                        clipper.IncludeItemByIndex( esp::g_esp_kill_sound_index );
                        while ( clipper.Step( ) )
                        {
                            for ( int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i )
                            {
                                PushID( i );
                                const bool item_selected = ( esp::g_esp_kill_sound_index == i );
                                bool v = item_selected;
                                if ( PopupEntries::toggle( std::nullopt, kill_items[ (size_t)i ].label_utf8, &v ) && esp::g_esp_kill_sound_index != i )
                                    esp::g_esp_kill_sound_index = i;
                                if ( item_selected )
                                    SetItemDefaultFocus( );
                                PopID( );
                            }
                        }
                        EndChild( );
                        PopStyleColor( );
                    }
                    else
                    {
                        PopupEntries::textColorOverride = ImColor( CThemes::current.colors.textDim );
                        PopupEntries::button( std::nullopt, "No .wav in Documents\\FloweringRecode\\killsound" );
                        PopupEntries::textColorOverride = std::nullopt;
                    }
                    pop_killsound.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::Middle, "Soul Animation##ent2_soul", &esp::g_soul_animation,
            { (ImVec4*)esp::g_soul_color_top, (ImVec4*)esp::g_soul_color_bottom },
            std::make_pair( &pop_soul, [&]( ) {
                if ( pop_soul.begin( ) )
                {
                    PopupEntries::toggle( std::nullopt, "Gradient", &esp::g_soul_gradient );
                    esp_popup_gradient_anim_lr( esp::g_soul_gradient_anim_left, esp::g_soul_gradient_anim_right );
                    PopupEntries::separator( );
                    PopupEntries::sliderFloat( std::nullopt, "Duration", &esp::g_soul_lifetime_sec, 0.5f, 8.0f );
                    pop_soul.end( );
                }
            } ) );

        CUIElements::toggle( ElemType::End, "Death Animation##ent2_death", &esp::g_kill_animated, { },
            std::make_pair( &pop_death, [&]( ) {
                if ( pop_death.begin( ) )
                {
                    draw_fade_controls( &esp::g_kill_fade_duration_sec );
                    pop_death.end( );
                }
            } ) );
    }
}

// ─── World > Visual ──────────────────────────────────────────

void alice::tabs::callWorld( int child )
{
    if ( child == 1 )
    {
        static CPopup pop_gren_trails( 180, "Grenade Trails", std::nullopt );
        CUIElements::toggle( ElemType::Begin, "Grenade##w_gren", &esp::g_esp_grenades,
            { (ImVec4*)esp::g_esp_grenade_icon_color, (ImVec4*)esp::g_esp_grenade_icon_color_grad } );
        CUIElements::toggle( ElemType::Middle, "Show Timer##w_gren_timer", &esp::g_esp_grenade_show_timer );
        CUIElements::toggle( ElemType::Middle, "Show Radius##w_gren_radius", &esp::g_esp_grenade_show_radius );
        CUIElements::toggle( ElemType::Middle, "Grenade Particles##w_gren_particles", &esp::g_esp_grenade_particles );
        CUIElements::toggle( ElemType::Middle, "Grenade Trails##w_gren_trails", &esp::g_esp_grenade_trails,
            { (ImVec4*)esp::g_esp_grenade_trail_color, (ImVec4*)esp::g_esp_grenade_trail_color_grad },
            std::make_pair( &pop_gren_trails, [&]( ) {
                if ( pop_gren_trails.begin( ) )
                {
                    PopupEntries::sliderFloat( std::nullopt, "Trail", &esp::g_esp_grenade_trail_length_sec, 0.08f, 2.00f );
                    PopupEntries::toggle( std::nullopt, "Trail Particles", &esp::g_esp_grenade_trail_particles );
                    pop_gren_trails.end( );
                }
            } ) );

        CUIElements::color( ElemType::Middle, "Smoke Color##w_smoke",
            { (ImVec4*)esp::g_esp_smoke_circle_outline_color } );

        CUIElements::color( ElemType::End, "Molotov Color##w_molo",
            { (ImVec4*)esp::g_esp_molotov_circle_outline_color } );
    }
    else if ( child == 2 )
    {
        CUIElements::toggle( ElemType::Single, "Overlay##misc_ovl", &Drawing::b_obs_bypass );
    }
}
