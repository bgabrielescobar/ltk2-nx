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
    o.quality = 1;       // should always lock back to 3 (FSR 1)
    o.output_height = 1080;
    o.gpu_frames = 1;    // should always lock back to 2
    o.widescreen = true;
    o.rumble = false;
    o.fast_start = true; // ignored/disabled by porting-kit standard
    o.internal_scale = 2;
    assert(fb::save_extra_options(path.c_str()));

    o = fb::ExtraOptions{};
    fb_present_quality = 0;
    fb_present_widescreen = 0;
    assert(fb::load_extra_options(path.c_str()));
    assert(o.show_fps == false);
    assert(o.fps_limit == 60);
    assert(o.quality == 3);
    assert(fb_present_quality == 3);
    assert(o.output_height == 720);
    assert(o.gpu_frames == 2);
    assert(o.widescreen == true);
    assert(fb_present_widescreen == 1);
    assert(o.rumble == false);
    assert(o.fast_start == false);
    assert(o.internal_scale == 2);

    // Reset internal_scale to 1 to test standard video navigation (6 rows) and auto-restart detection.
    o.internal_scale = 1;
    fb::ExtraMenu menu;
    menu.capture_boot();
    assert(!menu.open());
    assert(!menu.restart_pending());
    menu.input(fb::extra_toggle);
    assert(menu.open());
    assert(menu.title() == "Menú Extra");
    assert(menu.rows() == 6 && menu.label(1) == "Controles" && menu.label(5) == "Volver al juego");
    menu.input(fb::extra_accept); // Video y pantalla
    assert(menu.screen() == fb::ExtraScreen::video && menu.title() == "Video y pantalla" && menu.rows() == 5);
    assert(menu.label(0) == "Rendimiento en pantalla" && menu.value(0) == "No");
    assert(menu.label(1) == "Resolución 3D (reinicia)" && menu.value(1) == "1x (640×480)");
    assert(menu.label(2) == "Relación de aspecto" && menu.value(2) == "16:9");
    assert(menu.label(3) == "Filtro anisotrópico" && menu.value(3) == "4x");
    assert(menu.label(4) == "Vibración (HD Rumble)" && menu.value(4) == "No");

    // Overlay row cycles No -> FPS -> FPS + CPU/GPU/RAM -> No.
    assert(menu.input(fb::extra_accept) && menu.value(0) == "FPS" && fb::extra_options().show_fps && !fb::extra_options().show_stats);
    assert(menu.input(fb::extra_accept) && menu.value(0) == "FPS + CPU/GPU/RAM" && fb::extra_options().show_stats);
    assert(menu.input(fb::extra_accept) && menu.value(0) == "No" && !fb::extra_options().show_fps && !fb::extra_options().show_stats);
    assert(menu.input(fb::extra_left) && menu.value(0) == "FPS + CPU/GPU/RAM");

    // Change 3D resolution 1x -> 2x -> triggers restart_pending()
    menu.input(fb::extra_down);
    assert(menu.input(fb::extra_right) && menu.value(1) == "2x (1280×960)" && fb::extra_options().internal_scale == 2);
    assert(menu.restart_pending());

    // Toggle aspect and rumble
    menu.input(fb::extra_down);
    assert(menu.input(fb::extra_accept) && menu.value(2) == "4:3" && fb_present_widescreen == 0);
    menu.input(fb::extra_down);
    menu.input(fb::extra_down);
    assert(menu.input(fb::extra_accept) && menu.value(4) == "Sí" && fb::extra_options().rumble == true);

    // Back to main: row 5 shows "Aplicar y reiniciar", closing emits ExtraAction::restart_app
    menu.input(fb::extra_back);
    assert(menu.screen() == fb::ExtraScreen::main && menu.label(5) == "Aplicar y reiniciar");
    menu.input(fb::extra_back);
    assert(!menu.open() && menu.take_action() == fb::ExtraAction::restart_app);

    // Controls screen: Invertir cámara X / Y + persistence
    fb::ExtraMenu controls;
    controls.capture_boot();
    controls.input(fb::extra_toggle);
    controls.input(fb::extra_down); // row 1 = Controles
    controls.input(fb::extra_accept);
    assert(controls.screen() == fb::ExtraScreen::controls && controls.title() == "Controles" && controls.rows() == 3);
    assert(controls.label(0) == "Invertir cámara X" && controls.value(0) == "No");
    assert(controls.label(1) == "Invertir cámara Y" && controls.value(1) == "No");
    assert(controls.input(fb::extra_accept) && controls.value(0) == "Sí" && fb::extra_options().invert_cam_x);
    controls.input(fb::extra_down);
    assert(controls.input(fb::extra_accept) && controls.value(1) == "Sí" && fb::extra_options().invert_cam_y);
    assert(fb::save_extra_options(path.string().c_str()));
    fb::extra_options() = fb::ExtraOptions{};
    assert(fb::load_extra_options(path.string().c_str()) && fb::extra_options().invert_cam_x && fb::extra_options().invert_cam_y);
    controls.set_notice("Ajuste guardado");
    assert(controls.notice() == "Ajuste guardado");
    controls.input(fb::extra_down); // clears notice, moves to Volver
    assert(controls.notice().empty());
    assert(!controls.input(fb::extra_accept) && controls.screen() == fb::ExtraScreen::main);

    // Saves screen: row 2 on main, 2 rows (no fast_start)
    fb::ExtraMenu saves;
    saves.capture_boot();
    saves.input(fb::extra_toggle);
    saves.input(fb::extra_down); saves.input(fb::extra_down);
    saves.input(fb::extra_accept);
    assert(saves.screen() == fb::ExtraScreen::saves && saves.rows() == 2);
    assert(saves.label(0) == "Importar .gci" && saves.value(0) == "›" && saves.label(1) == "Volver");

    // Trucos: row 3 on main; Vida Normal -> x2 -> x3 -> x5 -> Infinita -> Normal; EXP/Oro cycle and persist.
    fb::ExtraMenu cheats;
    cheats.capture_boot();
    cheats.input(fb::extra_toggle);
    assert(cheats.rows() == 6 && cheats.label(3) == "Trucos" && cheats.label(4) == "Idioma (reinicia)" && cheats.label(5) == "Volver al juego");
    cheats.input(fb::extra_down); cheats.input(fb::extra_down); cheats.input(fb::extra_down);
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

    // Idioma: main row 4 toggles Spanish/English -> marks restart_pending; reverting clears restart_pending.
    fb::ExtraMenu language;
    language.capture_boot();
    language.input(fb::extra_toggle);
    assert(language.rows() == 6 && fb::extra_options().spanish && language.value(4) == "Español");
    for (int i = 0; i < 4; ++i) language.input(fb::extra_down);
    assert(language.input(fb::extra_accept) && language.value(4) == "English" && !fb::extra_options().spanish);
    assert(language.restart_pending() && language.label(5) == "Aplicar y reiniciar");
    assert(fb::save_extra_options(path.string().c_str()));
    fb::extra_options() = fb::ExtraOptions{};
    assert(fb::load_extra_options(path.string().c_str()) && !fb::extra_options().spanish);
    assert(language.input(fb::extra_right) && fb::extra_options().spanish);
    assert(!language.restart_pending() && language.label(5) == "Volver al juego");
    language.input(fb::extra_down);
    assert(!language.input(fb::extra_accept) && !language.open() && language.take_action() == fb::ExtraAction::none);

    std::filesystem::remove(path);
    std::puts("PASS extra-options: porting-kit menu (locked FSR 1 & GPU queue 2, Controles, 6 video rows, auto-restart)");
    return 0;
}
