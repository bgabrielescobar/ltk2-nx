#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace fb {
struct ExtraOptions {
    bool show_fps = true;
    // 0.8.31: the fragment ubershader left the menu (0.8.30 console: GPU 96 %, ~16 FPS in combat); a saved value
    // is ignored and ubershader.flag keeps it as an experiment.
    bool ubershader = false;
    unsigned internal_scale = 1; // EFB scale 1-3, applied at start (0.8.27)
    unsigned anisotropy = 4; // 1, 2, 4, 8, 16: mipmapped textures (0.8.26)
    bool show_stats = false; // CPU per core, GPU and RAM under the FPS (0.8.24)
    unsigned fps_limit = 60; // presenter cap; not a menu option since 0.8.28 (the game runs at 30)
    unsigned quality = 3; // Locked to FSR 1 (EASU+RCAS) across all ports
    unsigned output_height = 720;
    unsigned gpu_frames = 2; // Optimal 2-frame overlapping CPU/GPU pipeline
    bool widescreen = false; // false 4:3, true 16:9 fill
    bool rumble = true;      // Switch HD Rumble from GameCube SI motor
    bool fast_start = false;
    bool gpu_boost = true;   // Fixed 768 MHz (not a user menu option; normal-clock.flag disables)
    // Cheats (Trucos screen), 1 = off. hp_mult 0 = infinite health; otherwise damage / hp_mult.
    unsigned hp_mult = 1, exp_mult = 1, gold_mult = 1;
    // Text language: true = Spanish disc overlay (patch/ folder), false = original English.
    // Auto-restarts the NRO on menu close when changed.
    bool spanish = true;
    // Camera C-Stick axis inversion (Controles screen, live).
    bool invert_cam_x = false;
    bool invert_cam_y = false;
};
ExtraOptions& extra_options();
bool load_extra_options(const char* path);
bool save_extra_options(const char* path);

enum class ExtraScreen { game, main, video, controls, saves, imports, confirm_import, cheats };
enum class ExtraAction { none, refresh_imports, import_and_exit, restart_app };
enum ExtraButton : unsigned { extra_up=1, extra_down=2, extra_left=4, extra_right=8,
    extra_accept=16, extra_back=32, extra_toggle=64 };
class ExtraMenu {
    std::vector<ExtraScreen> stack_{ExtraScreen::game};
    unsigned focus_[8]{};
    std::vector<std::string> imports_;
    std::string notice_;
    ExtraAction action_=ExtraAction::none;
    unsigned boot_scale_ = 1;
    bool boot_spanish_ = true;
    bool boot_captured_ = false;
public:
    ExtraScreen screen() const { return stack_.back(); }
    bool open() const { return screen()!=ExtraScreen::game; }
    unsigned focus() const { return focus_[unsigned(screen())]; }
    void capture_boot() {
        boot_scale_ = extra_options().internal_scale;
        boot_spanish_ = extra_options().spanish;
        boot_captured_ = true;
    }
    bool restart_pending() const;
    unsigned rows() const {
        if (screen()==ExtraScreen::main) return 6;
        if (screen()==ExtraScreen::cheats) return 4;
        if (screen()==ExtraScreen::video) return 5;
        if (screen()==ExtraScreen::controls) return 3;
        if (screen()==ExtraScreen::saves) return 2;
        if (screen()==ExtraScreen::imports) return unsigned(imports_.size()+1);
        return 2;
    }
    void set_imports(std::vector<std::string> names){ imports_=std::move(names); focus_[unsigned(ExtraScreen::imports)]=0; }
    void set_notice(std::string text){ notice_=std::move(text); }
    const std::string& notice() const { return notice_; }
    unsigned selected_import() const { return focus_[unsigned(ExtraScreen::imports)]; }
    std::string selected_import_name() const { return selected_import()<imports_.size()?imports_[selected_import()]:""; }
    ExtraAction take_action(){ auto result=action_; action_=ExtraAction::none; return result; }
    bool input(unsigned pressed);
    std::string title() const;
    std::string label(unsigned row) const;
    std::string value(unsigned row) const;
    std::string help(unsigned row) const; // one line describing the row (0.8.26)
};
}
#include "presentation_options.h"
