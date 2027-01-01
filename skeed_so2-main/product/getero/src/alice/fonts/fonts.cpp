#include <cstdio>
//
// Created by rei on 12/2/2025.
//

#include "fonts.hpp"

// Embedded SF Compact / JetBrains Mono / FontAwesome were ~45 MB of source; system fonts are used instead.
static ImFont* add_system_font( const char* file, float size, ImFontConfig* cfg )
{
    char path[ 260 ];
    snprintf( path, sizeof path, "C:\\Windows\\Fonts\\%s", file );
    ImFont* f = ImGui::GetIO( ).Fonts->AddFontFromFileTTF( path, size, cfg, ImGui::GetIO( ).Fonts->GetGlyphRangesCyrillic( ) );
    return f ? f : ImGui::GetIO( ).Fonts->AddFontDefault( );
}

using alice::CFonts;
using alice::Font;

Font& CFonts::get( const std::string& key )
{
    return m_list[ key ];
}

void CFonts::init( )
{
    ImFontConfig main_cfg;
    ImGui::GetIO( ).Fonts->TexGlyphPadding = 1;
    const float s = (float)Font::kMaxFontScale;

    m_list[ std::string( "primary" ) ] = { add_system_font( "segoeui.ttf", 14.f * s, &main_cfg ), 14 };
    m_list[ std::string( "icons" ) ] = m_list[ "primary" ];
    m_list[ std::string( "small" ) ] = { add_system_font( "segoeuib.ttf", 10.f * s, &main_cfg ), 20 };
    m_list[ std::string( "bold" ) ] = { add_system_font( "segoeuib.ttf", 14.f * s, &main_cfg ), 14 };
    m_list[ std::string( "title" ) ] = { add_system_font( "segoeuib.ttf", 16.f * s, &main_cfg ), 16 };
    m_list[ std::string( "large" ) ] = { add_system_font( "segoeuib.ttf", 20.f * s, &main_cfg ), 20 };
    m_list[ std::string( "monospace" ) ] = { add_system_font( "consola.ttf", 14.f * s, &main_cfg ), 14 };

    ImGui::GetIO( ).FontGlobalScale = 1.f / Font::kMaxFontScale; // TODO
}