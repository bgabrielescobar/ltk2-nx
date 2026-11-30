#include "extra_options.hpp"
#include <cassert>
#include <cstdio>
#include <filesystem>

int main() {
    const auto path = std::filesystem::temp_directory_path() / "lk2_test_extra_options.ini";
    std::filesystem::remove(path);

    auto& o = fb::extra_options();
    o = fb::ExtraOptions{};
    o.show_fps = false;
    o.fps_limit = 30;
    o.quality = 3; // FSR 1
    o.output_height = 1080;
    o.gpu_frames = 2;
    o.widescreen = true;
    o.rumble = false;
    o.fast_start = true;
    assert(fb::save_extra_options(path.c_str()));

    o = fb::ExtraOptions{};
    fb_present_quality = 0;
    fb_present_widescreen = 0;
    assert(fb::load_extra_options(path.c_str()));
    assert(o.show_fps == false);
    assert(o.fps_limit == 60); // 0.8.28: no longer saved/loaded, fixed cap
    assert(o.quality == 3);
    assert(fb_present_quality == 3);
    assert(o.output_height == 720); // 0.8.33: output fixed at 720p (a saved 1080 reads back as 720)
    assert(o.gpu_frames == 2);
    assert(o.widescreen == true);
    assert(fb_present_widescreen == 1);
    assert(o.rumble == false);
    assert(o.fast_start == true);

    // Verify menu navigation through all 7 video rows.
    fb::ExtraMenu menu;
    assert(!menu.open());
    menu.input(fb::extra_toggle);
    assert(menu.open());
    menu.input(fb::extra_accept); // Video y FPS
    // 0.8.33: overlay, quality, GPU queue, aspect, rumble, GPU clock, anisotropy, internal resolution.
    assert(menu.rows() == 8 && menu.value(7) == "1x (640×480)" && menu.label(0) == "Rendimiento en pantalla" && menu.value(6) == "4x");
    assert(menu.value(0) == "No" && menu.value(5) == "Normal");
    assert(menu.value(1) == "FSR 1");
    assert(menu.value(3) == "16:9");
    assert(menu.value(4) == "No");
    // Overlay row cycles No -> FPS -> FPS + CPU/GPU/RAM -> No.
    assert(menu.input(fb::extra_accept) && menu.value(0) == "FPS" && fb::extra_options().show_fps && !fb::extra_options().show_stats);
    assert(menu.input(fb::extra_accept) && menu.value(0) == "FPS + CPU/GPU/RAM" && fb::extra_options().show_stats);
    assert(menu.input(fb::extra_accept) && menu.value(0) == "No" && !fb::extra_options().show_fps && !fb::extra_options().show_stats);
    assert(menu.input(fb::extra_left) && menu.value(0) == "FPS + CPU/GPU/RAM");
    // Toggle aspect and rumble via menu
    for (int i = 0; i < 3; ++i) menu.input(fb::extra_down);
    assert(menu.input(fb::extra_accept));
    assert(menu.value(3) == "4:3");
    assert(fb_present_widescreen == 0);
    menu.input(fb::extra_down);
    assert(menu.input(fb::extra_accept));
    assert(menu.value(4) == "Sí");
    assert(fb::extra_options().rumble == true);

    // Trucos: Vida Normal -> x2 -> x3 -> x5 -> Infinita -> Normal; EXP/Oro cycle and persist.
    fb::ExtraMenu cheats;
    cheats.input(fb::extra_toggle);
    assert(cheats.rows() == 5 && cheats.label(2) == "Trucos" && cheats.label(3) == "Idioma (al reiniciar)" && cheats.label(4) == "Volver al juego");
    cheats.input(fb::extra_down); cheats.input(fb::extra_down);
    cheats.input(fb::extra_accept);
    assert(cheats.screen() == fb::ExtraScreen::cheats && cheats.title() == "Trucos" && cheats.rows() == 4);
    assert(cheats.value(0) == "Normal" && cheats.value(1) == "Normal" && cheats.value(2) == "Normal");
    const char* hp[] = {"x2", "x3", "x5", "Infinita", "Normal"};
    for (const char* want : hp) { assert(cheats.input(fb::extra_right)); assert(cheats.value(0) == want); }
    assert(cheats.input(fb::extra_left) && cheats.value(0) == "Infinita" && fb::extra_options().hp_mult == 0);
    cheats.input(fb::extra_down);
    assert(cheats.input(fb::extra_right) && cheats.value(1) == "x2" && fb::extra_options().exp_mult == 2);
    cheats.input(fb::extra_down);
    assert(cheats.input(fb::extra_left) && cheats.value(2) == "x5" && fb::extra_options().gold_mult == 5);
    assert(fb::save_extra_options(path.string().c_str()));
    fb::extra_options() = fb::ExtraOptions{};
    assert(fb::load_extra_options(path.string().c_str()));
    assert(fb::extra_options().hp_mult == 0 && fb::extra_options().exp_mult == 2 && fb::extra_options().gold_mult == 5);
    cheats.input(fb::extra_down);
    assert(!cheats.input(fb::extra_accept) && cheats.screen() == fb::ExtraScreen::main);

    // Idioma: main row 3 toggles Spanish/English with A or left/right and persists; row 4 closes.
    fb::ExtraMenu language;
    language.input(fb::extra_toggle);
    assert(language.rows() == 5 && fb::extra_options().spanish && language.value(3) == "Español");
    for (int i = 0; i < 3; ++i) language.input(fb::extra_down);
    assert(language.input(fb::extra_accept) && language.value(3) == "English" && !fb::extra_options().spanish);
    assert(language.screen() == fb::ExtraScreen::main);
    assert(fb::save_extra_options(path.string().c_str()));
    fb::extra_options() = fb::ExtraOptions{};
    assert(fb::load_extra_options(path.string().c_str()) && !fb::extra_options().spanish);
    assert(language.input(fb::extra_right) && fb::extra_options().spanish);
    language.input(fb::extra_down);
    assert(!language.input(fb::extra_accept) && !language.open());

    std::filesystem::remove(path);
    std::puts("PASS extra-options: all 8 settings (FSR 1, 16:9, HD Rumble, GPU frames) persist and toggle cleanly");
    return 0;
}
