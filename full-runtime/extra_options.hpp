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
    unsigned quality = 0; // 0 crisp, 1 smooth, 2 sharpened, 3 FSR 1 (EASU+RCAS)
    unsigned output_height = 720;
    unsigned gpu_frames = 1; // 1 low-latency, 2 overlapping CPU/GPU pipeline
    bool widescreen = false; // false 4:3, true 16:9 fill
    bool rumble = true;      // Switch HD Rumble from GameCube SI motor
    bool fast_start = false;
    bool gpu_boost = false;  // GPU at 768 MHz (docked rate) while playing; more battery and heat
    // Cheats (Trucos screen), 1 = off. hp_mult 0 = infinite health; otherwise damage / hp_mult.
    unsigned hp_mult = 1, exp_mult = 1, gold_mult = 1;
    // Text language: true = Spanish disc overlay (patch/ folder), false = original English.
    // Read once at boot (the overlay patches the FST before the game starts), so a change applies on restart.
    bool spanish = true;
};
ExtraOptions& extra_options();
bool load_extra_options(const char* path);
bool save_extra_options(const char* path);

enum class ExtraScreen { game, main, video, saves, imports, confirm_import, cheats };
enum class ExtraAction { none, refresh_imports, import_and_exit };
enum ExtraButton : unsigned { extra_up=1, extra_down=2, extra_left=4, extra_right=8,
    extra_accept=16, extra_back=32, extra_toggle=64 };
class ExtraMenu {
    std::vector<ExtraScreen> stack_{ExtraScreen::game};
    unsigned focus_[7]{};
    std::vector<std::string> imports_;
    ExtraAction action_=ExtraAction::none;
public:
    ExtraScreen screen() const { return stack_.back(); }
    bool open() const { return screen()!=ExtraScreen::game; }
    unsigned focus() const { return focus_[unsigned(screen())]; }
    unsigned rows() const {
        if (screen()==ExtraScreen::main) return 5;
        if (screen()==ExtraScreen::cheats) return 4;
        if (screen()==ExtraScreen::video) return 10;
        if (screen()==ExtraScreen::saves) return 3;
        if (screen()==ExtraScreen::imports) return unsigned(imports_.size()+1);
        return 2;
    }
    void set_imports(std::vector<std::string> names){ imports_=std::move(names); focus_[unsigned(ExtraScreen::imports)]=0; }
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
