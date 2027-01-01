#pragma once

#include <string>
#include <vector>

struct KillSoundItem
{
	std::string label_utf8;
	std::wstring path;
};

namespace kill_sound
{
	void scan_folder(std::vector<KillSoundItem>& out);
	// PCM 16-bit mono/stereo .wav; volume 0..1. Иначе тихий выход (без PlaySound, чтобы не ломать громкость).
	void play_file(const std::wstring& path, float volume01);
	void shutdown();
}
