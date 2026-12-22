#include "TabBuilders.hpp"

#include <nxui/core/I18n.hpp>
#include <ui/AccentPalette.hpp>
#include <ui/GradientStyle.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {
std::string wallpaperLabel(const std::string& path) {
    if (path.empty())
        return "None (theme image)";
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}
} // namespace

SettingsScreen::Tab settings::tabs::BackgroundsTab::build(SettingsScreen& screen) {
    using ItemType = SettingsScreen::ItemType;
    using SettingItem = SettingsScreen::SettingItem;
    auto& i18n = nxui::I18n::instance();

    SettingsScreen::Tab tab;
    tab.name = i18n.tr("settings.tabs.backgrounds", "Backgrounds");

    SettingItem wallpaperSection;
    wallpaperSection.type = ItemType::Section;
    wallpaperSection.label = i18n.tr("settings.backgrounds.wallpaper_section",
                                     "Wallpaper");
    tab.items.push_back(std::move(wallpaperSection));

    SettingItem choose;
    choose.type = ItemType::Action;
    choose.label = i18n.tr("settings.backgrounds.wallpaper", "Wallpaper");
    choose.buttonLabel = i18n.tr("settings.backgrounds.wallpaper_choose", "Choose");
    choose.description = i18n.tr("settings.backgrounds.wallpaper_choose_desc",
        "Pick a PNG, JPEG, WebP, GIF or Motion-JPEG MP4 from "
        "sdmc:/config/SwitchU/wallpapers. The picker shows a full preview before "
        "anything is applied. PNG and JPEG files are still wallpapers.");
    choose.infoText = wallpaperLabel(screen.wallpaperPath());
    choose.onChange = [&screen](SettingItem&) {
        screen.notifyWallpaperPicker();
    };
    tab.items.push_back(std::move(choose));

    SettingItem animate;
    animate.type = ItemType::Toggle;
    animate.label = i18n.tr("settings.backgrounds.wallpaper_animate",
                            "Animate wallpapers");
    animate.description = i18n.tr("settings.backgrounds.wallpaper_animate_desc",
        "Play animated WebP, GIF and Motion-JPEG MP4 files. PNG and JPEG stills "
        "always display, whether this is on or off.");
    animate.boolVal = screen.wallpaperAnimated();
    animate.anim01 = animate.boolVal ? 1.f : 0.f;
    animate.onChange = [&screen](SettingItem& self) {
        screen.setWallpaperAnimated(self.boolVal);
        screen.notifyWallpaperAnimated(self.boolVal);
    };
    tab.items.push_back(std::move(animate));

    SettingItem fps;
    fps.type = ItemType::Slider;
    fps.label = i18n.tr("settings.backgrounds.wallpaper_fps",
                        "Animation frame rate");
    fps.description = i18n.tr("settings.backgrounds.wallpaper_fps_desc",
        "Upper bound for animated wallpapers. Lower values use less CPU and "
        "battery; still PNG and JPEG wallpapers ignore this setting.");
    fps.sliderSteps = 25;
    fps.valueBase = 5;
    fps.valueSpan = 25;
    fps.valueSuffix = " fps";
    fps.floatVal = (std::clamp(screen.wallpaperFps(), 5, 30) - 5) / 25.f;
    fps.anim01 = fps.floatVal;
    fps.enabled = screen.wallpaperAnimated();
    fps.onChange = [&screen](SettingItem& self) {
        const int value = 5 + static_cast<int>(
            std::lround(std::clamp(self.floatVal, 0.f, 1.f) * 25.f));
        self.floatVal = (value - 5) / 25.f;
        screen.setWallpaperFps(value);
        screen.notifyWallpaperFps(value);
    };
    tab.items.push_back(std::move(fps));

    SettingItem wallpaperHint;
    wallpaperHint.type = ItemType::Info;
    wallpaperHint.label = i18n.tr("settings.backgrounds.wallpaper_hint",
                                  "Wallpaper folder");
    wallpaperHint.infoText = i18n.tr("settings.backgrounds.wallpaper_hint_text",
        "Put files in sdmc:/config/SwitchU/wallpapers. Supported formats: "
        "PNG, JPEG, WebP, GIF, and Motion-JPEG MP4.");
    tab.items.push_back(std::move(wallpaperHint));

    SettingItem section;
    section.type = ItemType::Section;
    section.label = i18n.tr("settings.backgrounds.section", "Per-game backgrounds");
    tab.items.push_back(std::move(section));

    SettingItem resolution;
    resolution.type = ItemType::Selector;
    resolution.label = i18n.tr("settings.backgrounds.resolution", "Background resolution");
    resolution.description = i18n.tr("settings.backgrounds.resolution_desc",
        "Canvas the SteamGridDB hero is decoded at for the per-game background. "
        "Full is sharpest; the lower sizes use less memory and read less from "
        "the SD card, which makes scrolling through games feel quicker.");
    resolution.options = {
        i18n.tr("settings.backgrounds.res_full", "Full (720p)"),
        i18n.tr("settings.backgrounds.res_balanced", "Balanced (540p)"),
        i18n.tr("settings.backgrounds.res_fast", "Fast (360p)"),
    };
    resolution.intVal = std::clamp(screen.heroBackdropResolution(), 0, 2);
    resolution.onChange = [&screen](SettingItem& self) {
        screen.setHeroBackdropResolutionState(self.intVal);
        screen.notifyHeroBackdropResolution();
    };
    tab.items.push_back(std::move(resolution));

    SettingItem blur;
    blur.type = ItemType::Slider;
    blur.label = i18n.tr("settings.backgrounds.blur", "Background blur");
    blur.description = i18n.tr("settings.backgrounds.blur_desc",
        "Softens the per-game background so the icons and the title stay readable "
        "over busy artwork. 0% keeps the hero exactly as SteamGridDB provided "
        "it; the blur is applied once when the art is decoded.");
    blur.sliderSteps = 100;
    blur.valueSpan = 100;
    blur.hasReset = true;
    blur.resetValue = 0.f;
    blur.floatVal = std::clamp(screen.heroBackdropBlur(), 0, 100) / 100.f;
    blur.anim01 = blur.floatVal;
    blur.infoText = std::to_string(std::clamp(screen.heroBackdropBlur(), 0, 100)) + "%";
    blur.onChange = [&screen](SettingItem& self) {
        const int pct = static_cast<int>(
            std::lround(std::clamp(self.floatVal, 0.f, 1.f) * 100.f));
        screen.setHeroBackdropBlurState(pct);
        self.infoText = std::to_string(screen.heroBackdropBlur()) + "%";
        screen.notifyHeroBackdropBlur();
    };
    tab.items.push_back(std::move(blur));

    SettingItem fadeIn;
    fadeIn.type = ItemType::Slider;
    fadeIn.label = i18n.tr("settings.backgrounds.hero_fade",
                           "Per-game fade-in");
    fadeIn.description = i18n.tr("settings.backgrounds.hero_fade_desc",
        "How long a new per-game background takes to fade in once its artwork "
        "is ready. A longer fade hides the texture upload; 0 shows the art on "
        "the frame it arrives.");
    fadeIn.sliderSteps = 100;  // 0..10000 ms in 100 ms steps
    fadeIn.valueSpan = 100;
    fadeIn.hasReset = true;
    fadeIn.resetValue = 30.f / 100.f;
    fadeIn.floatVal = std::clamp(screen.heroFadeInMs(), 0, 10000) / 10000.f;
    fadeIn.anim01 = fadeIn.floatVal;
    {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%.1f s", fadeIn.floatVal * 10.f);
        fadeIn.infoText = buf;
    }
    fadeIn.onChange = [&screen](SettingItem& self) {
        const int steps = static_cast<int>(
            std::lround(std::clamp(self.floatVal, 0.f, 1.f) * 100.f));
        const int ms = steps * 100;
        self.floatVal = steps / 100.f;
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%.1f s", ms / 1000.f);
        self.infoText = buf;
        screen.setHeroFadeInMs(ms);
        screen.notifyHeroFadeIn(ms);
    };
    tab.items.push_back(std::move(fadeIn));

    SettingItem hint;
    hint.type = ItemType::Info;
    hint.label = i18n.tr("settings.backgrounds.hint", "Storage");
    hint.infoText = i18n.tr("settings.backgrounds.hint_text",
        "Each size keeps its own decoded cache on the SD card, so switching "
        "does not re-decode art you already have at another size.");
    tab.items.push_back(std::move(hint));

    SettingItem motionSection;
    motionSection.type = ItemType::Section;
    motionSection.label = i18n.tr("settings.backgrounds.motion_section", "Background motion");
    tab.items.push_back(std::move(motionSection));

    SettingItem drift;
    drift.type = ItemType::Toggle;
    drift.label = i18n.tr("settings.backgrounds.drift", "Slow background drift");
    drift.description = i18n.tr("settings.backgrounds.drift_desc",
        "Pans the wallpaper and the per-game backdrop slowly left and right, so "
        "the background never sits completely still. The art is slightly "
        "overscanned so no edge shows while it moves.");
    drift.boolVal = screen.backgroundDrift();
    drift.anim01 = drift.boolVal ? 1.f : 0.f;
    drift.onChange = [&screen](SettingItem& self) {
        screen.setBackgroundDrift(self.boolVal);
        screen.notifyBackgroundDrift(self.boolVal);
    };
    tab.items.push_back(std::move(drift));

    SettingItem driftSpeed;
    driftSpeed.type = ItemType::Slider;
    driftSpeed.label = i18n.tr("settings.backgrounds.drift_speed", "Drift speed");
    driftSpeed.description = i18n.tr("settings.backgrounds.drift_speed_desc",
        "How quickly the background completes one left-right pass. 1% is a slow "
        "crawl, 100% crosses in about twelve seconds.");
    driftSpeed.sliderSteps = 99;
    driftSpeed.valueBase = 1;
    driftSpeed.valueSpan = 99;
    driftSpeed.hasReset = true;
    driftSpeed.resetValue = (35 - 1) / 99.f;
    driftSpeed.floatVal =
        (std::clamp(screen.backgroundDriftSpeed(), 1, 100) - 1) / 99.f;
    driftSpeed.anim01 = driftSpeed.floatVal;
    driftSpeed.enabled = drift.boolVal;
    driftSpeed.onChange = [&screen](SettingItem& self) {
        const int pct = 1 + static_cast<int>(
            std::lround(std::clamp(self.floatVal, 0.f, 1.f) * 99.f));
        screen.setBackgroundDriftSpeed(pct);
        screen.notifyBackgroundDriftSpeed(pct);
    };
    tab.items.push_back(std::move(driftSpeed));

    SettingItem shapes;
    shapes.type = ItemType::Toggle;
    shapes.label = i18n.tr("settings.backgrounds.shapes", "Drifting shapes");
    shapes.description = i18n.tr("settings.backgrounds.shapes_desc",
        "The floating glass shapes drawn over the wallpaper. Turn them off to "
        "keep the gradient and the wallpaper on their own.");
    shapes.boolVal = screen.backgroundShapes();
    shapes.anim01 = shapes.boolVal ? 1.f : 0.f;
    shapes.onChange = [&screen](SettingItem& self) {
        screen.setBackgroundShapes(self.boolVal);
        screen.notifyBackgroundShapes(self.boolVal);
    };
    tab.items.push_back(std::move(shapes));

    SettingItem gradientSection;
    gradientSection.type = ItemType::Section;
    gradientSection.label = i18n.tr("settings.backgrounds.gradient_section",
                                    "Background gradient");
    tab.items.push_back(std::move(gradientSection));

    std::vector<std::string> gradientNames;
    std::vector<nxui::Color> gradientSwatches;
    for (const auto& entry : switchu::ui::accent::palette()) {
        gradientNames.push_back(i18n.tr(entry.key, entry.fallback));
        gradientSwatches.push_back(entry.color);
    }

    const std::size_t gradientToggleIndex = tab.items.size();
    SettingItem gradient;
    gradient.type = ItemType::Toggle;
    gradient.label = i18n.tr("settings.backgrounds.gradient", "Animated gradient");
    gradient.description = i18n.tr("settings.backgrounds.gradient_desc",
        "Animates a multi-colour gradient across the background continuously, "
        "including while the carousel is scrolling. Choose a pattern and up to "
        "five colours. A wallpaper is tinted so the colours stay visible. Off "
        "uses the static gradient; a selected main colour paints the background "
        "and the moving pattern stays on top.");
    gradient.boolVal = screen.backgroundGradientAnimated();
    gradient.anim01 = gradient.boolVal ? 1.f : 0.f;
    gradient.onChange = [&screen](SettingItem& self) {
        screen.setBackgroundGradientState(self.boolVal,
                                          screen.backgroundGradientColorA(),
                                          screen.backgroundGradientColorB(),
                                          screen.backgroundGradientColorC(),
                                          screen.backgroundGradientColorD(),
                                          screen.backgroundGradientColorE(),
                                          screen.backgroundGradientColorCount(),
                                          screen.backgroundGradientStyle());
        screen.notifyBackgroundGradient(self.boolVal);
    };
    tab.items.push_back(std::move(gradient));

    const std::size_t gradientStyleIndex = tab.items.size();
    SettingItem gradientStyle;
    gradientStyle.type = ItemType::Selector;
    gradientStyle.label = i18n.tr("settings.backgrounds.gradient_style",
                                  "Gradient style");
    gradientStyle.description = i18n.tr(        "settings.backgrounds.gradient_style_desc",
        "Pattern the animated colours follow: a silk light wave, concentric "
        "hoops, floating light pools, flowing curves, architectural beams, "
        "ambient splotches, a slow spiral, a PS3-style silk sheet or a soft "
        "mesh gradient. Every style, including the PS3 sheet and Mesh field, "
        "takes its colour from the gradient colors below. Choosing PS3 or Mesh "
        "starts it with a matching palette while the colors are still stock; "
        "your own colors are never replaced. The default main-colour blend is "
        "softened or cleared, and every colour and strength stays editable. "
        "Each style has its own speed, strength, scale, detail, closeness and "
        "variation under Pattern tuning.");
    gradientStyle.options = {
        i18n.tr("settings.backgrounds.gradient_style_sweep", "Sweep"),
        i18n.tr("settings.backgrounds.gradient_style_hoops", "Hoops"),
        i18n.tr("settings.backgrounds.gradient_style_dots", "Dots"),
        i18n.tr("settings.backgrounds.gradient_style_curves", "Curves"),
        i18n.tr("settings.backgrounds.gradient_style_lines", "Lines"),
        i18n.tr("settings.backgrounds.gradient_style_splotches", "Splotches"),
        i18n.tr("settings.backgrounds.gradient_style_spiral", "Spiral"),
        i18n.tr("settings.backgrounds.gradient_style_ps3", "PS3"),
        i18n.tr("settings.backgrounds.gradient_style_mesh", "Mesh"),
    };
    gradientStyle.intVal = std::clamp(screen.backgroundGradientStyle(), 0,
                                      switchu::ui::kGradientStyleCount - 1);
    // Keep styles selectable even with one colour: PS3 and Mesh seed their own
    // palettes on selection, and other styles can be chosen before adding
    // colours without changing the solid background yet.
    gradientStyle.enabled = screen.backgroundGradientAnimated();
    gradientStyle.onChange = [&screen](SettingItem& self) {
        const int value = std::clamp(self.intVal, 0,
                                     switchu::ui::kGradientStyleCount - 1);
        screen.setBackgroundGradientState(screen.backgroundGradientAnimated(),
                                          screen.backgroundGradientColorA(),
                                          screen.backgroundGradientColorB(),
                                          screen.backgroundGradientColorC(),
                                          screen.backgroundGradientColorD(),
                                          screen.backgroundGradientColorE(),
                                          screen.backgroundGradientColorCount(),
                                          value);
        screen.notifyBackgroundGradientStyle(value);
    };
    tab.items.push_back(std::move(gradientStyle));

    SettingItem tuningSection;
    tuningSection.type = ItemType::Section;
    tuningSection.label = i18n.tr("settings.backgrounds.gradient_tuning_section",
                                  "Pattern tuning");
    tab.items.push_back(std::move(tuningSection));

    const int tuningStyle = std::clamp(screen.backgroundGradientStyle(), 0,
                                       switchu::ui::kGradientStyleCount - 1);
    // The sliders below always edit the selected style, so name it in a
    // read-only row rather than making the user scroll back up to check.
    const std::size_t gradientTuningTargetIndex = tab.items.size();
    SettingItem gradientTuningTarget;
    gradientTuningTarget.type = ItemType::Info;
    gradientTuningTarget.label = i18n.tr(
        "settings.backgrounds.gradient_tuning_target", "Editing");
    gradientTuningTarget.infoText =
        tab.items[gradientStyleIndex].options[static_cast<std::size_t>(tuningStyle)];
    tab.items.push_back(std::move(gradientTuningTarget));
    const bool tuningAvailable = screen.backgroundGradientAnimated() &&
                                 screen.backgroundGradientColorCount() > 1;

    const std::size_t gradientStyleSpeedIndex = tab.items.size();
    SettingItem gradientStyleSpeed;
    gradientStyleSpeed.type = ItemType::Slider;
    gradientStyleSpeed.label = i18n.tr("settings.backgrounds.gradient_style_speed",
                                       "Pattern speed");
    gradientStyleSpeed.description = i18n.tr(
        "settings.backgrounds.gradient_style_speed_desc",
        "How quickly the selected style moves. 100% is the tuned pace: the "
        "silk wave drifts, hoops breathe, lights wander. Lower is almost still, "
        "higher is clearly moving. Each style keeps its own value.");
    gradientStyleSpeed.sliderSteps = 175;
    gradientStyleSpeed.valueBase = 25;
    gradientStyleSpeed.valueSpan = 175;
    gradientStyleSpeed.valueSuffix = "%";
    gradientStyleSpeed.hasReset = true;
    gradientStyleSpeed.resetValue = (100 - 25) / 175.f;
    gradientStyleSpeed.floatVal =
        (std::clamp(screen.backgroundGradientStyleSpeed(tuningStyle), 25, 200) - 25) / 175.f;
    gradientStyleSpeed.anim01 = gradientStyleSpeed.floatVal;
    gradientStyleSpeed.enabled = tuningAvailable;
    gradientStyleSpeed.onChange = [&screen](SettingItem& self) {
        const int value = 25 + static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 175.f));
        self.floatVal = (value - 25) / 175.f;
        const int style = std::clamp(screen.backgroundGradientStyle(), 0,
                                     switchu::ui::kGradientStyleCount - 1);
        screen.setBackgroundGradientStyleTuningState(
            style, value,
            screen.backgroundGradientStyleIntensity(style),
            screen.backgroundGradientStyleScale(style),
            screen.backgroundGradientStyleDetail(style),
            screen.backgroundGradientStyleCloseness(style),
            screen.backgroundGradientStyleVariation(style));
        screen.notifyBackgroundGradientStyleSpeed(style, value);
    };
    tab.items.push_back(std::move(gradientStyleSpeed));

    const std::size_t gradientStyleIntensityIndex = tab.items.size();
    SettingItem gradientStyleIntensity;
    gradientStyleIntensity.type = ItemType::Slider;
    gradientStyleIntensity.label = i18n.tr(
        "settings.backgrounds.gradient_style_intensity", "Pattern strength");
    gradientStyleIntensity.description = i18n.tr(
        "settings.backgrounds.gradient_style_intensity_desc",
        "How strongly the selected style lights the background. 0% leaves only "
        "the deep graded field, 100% is the tuned look, and higher pushes the "
        "ribbons and lights brighter. Each style keeps its own value.");
    gradientStyleIntensity.sliderSteps = 150;
    gradientStyleIntensity.valueSpan = 150;
    gradientStyleIntensity.valueSuffix = "%";
    gradientStyleIntensity.hasReset = true;
    gradientStyleIntensity.resetValue = 100 / 150.f;
    gradientStyleIntensity.floatVal = std::clamp(
        screen.backgroundGradientStyleIntensity(tuningStyle), 0, 150) / 150.f;
    gradientStyleIntensity.anim01 = gradientStyleIntensity.floatVal;
    gradientStyleIntensity.enabled = tuningAvailable;
    gradientStyleIntensity.onChange = [&screen](SettingItem& self) {
        const int value = static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 150.f));
        self.floatVal = value / 150.f;
        const int style = std::clamp(screen.backgroundGradientStyle(), 0,
                                     switchu::ui::kGradientStyleCount - 1);
        screen.setBackgroundGradientStyleTuningState(
            style,
            screen.backgroundGradientStyleSpeed(style),
            value,
            screen.backgroundGradientStyleScale(style),
            screen.backgroundGradientStyleDetail(style),
            screen.backgroundGradientStyleCloseness(style),
            screen.backgroundGradientStyleVariation(style));
        screen.notifyBackgroundGradientStyleIntensity(style, value);
    };
    tab.items.push_back(std::move(gradientStyleIntensity));

    const std::size_t gradientStyleScaleIndex = tab.items.size();
    SettingItem gradientStyleScale;
    gradientStyleScale.type = ItemType::Slider;
    gradientStyleScale.label = i18n.tr("settings.backgrounds.gradient_style_scale",
                                       "Pattern scale");
    gradientStyleScale.description = i18n.tr(
        "settings.backgrounds.gradient_style_scale_desc",
        "Feature size for the selected style: broader silk bands, larger light "
        "pools and blobs, thicker beams, or a tighter spiral. Each style keeps "
        "its own value.");
    gradientStyleScale.sliderSteps = 150;
    gradientStyleScale.valueBase = 50;
    gradientStyleScale.valueSpan = 150;
    gradientStyleScale.valueSuffix = "%";
    gradientStyleScale.hasReset = true;
    gradientStyleScale.resetValue = (100 - 50) / 150.f;
    gradientStyleScale.floatVal =
        (std::clamp(screen.backgroundGradientStyleScale(tuningStyle), 50, 200) - 50) / 150.f;
    gradientStyleScale.anim01 = gradientStyleScale.floatVal;
    gradientStyleScale.enabled = tuningAvailable;
    gradientStyleScale.onChange = [&screen](SettingItem& self) {
        const int value = 50 + static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 150.f));
        self.floatVal = (value - 50) / 150.f;
        const int style = std::clamp(screen.backgroundGradientStyle(), 0,
                                     switchu::ui::kGradientStyleCount - 1);
        screen.setBackgroundGradientStyleTuningState(
            style,
            screen.backgroundGradientStyleSpeed(style),
            screen.backgroundGradientStyleIntensity(style),
            value,
            screen.backgroundGradientStyleDetail(style),
            screen.backgroundGradientStyleCloseness(style),
            screen.backgroundGradientStyleVariation(style));
        screen.notifyBackgroundGradientStyleScale(style, value);
    };
    tab.items.push_back(std::move(gradientStyleScale));

    const std::size_t gradientStyleDetailIndex = tab.items.size();
    SettingItem gradientStyleDetail;
    gradientStyleDetail.type = ItemType::Slider;
    gradientStyleDetail.label = i18n.tr(
        "settings.backgrounds.gradient_style_detail", "Pattern detail");
    gradientStyleDetail.description = i18n.tr(
        "settings.backgrounds.gradient_style_detail_desc",
        "How much fine structure the selected pattern draws: extra silk bands, "
        "light pools, filaments or blobs, or tighter spiral turns, plus deeper "
        "wobble, thicker beams and richer sparkles. Lower is smoother and "
        "cheaper; higher adds features where the pattern has room. Each style "
        "keeps its own value.");
    gradientStyleDetail.sliderSteps = 150;
    gradientStyleDetail.valueBase = 25;
    gradientStyleDetail.valueSpan = 150;
    gradientStyleDetail.valueSuffix = "%";
    gradientStyleDetail.hasReset = true;
    gradientStyleDetail.resetValue = (100 - 25) / 150.f;
    gradientStyleDetail.floatVal =
        (std::clamp(screen.backgroundGradientStyleDetail(tuningStyle), 25, 175) - 25) / 150.f;
    gradientStyleDetail.anim01 = gradientStyleDetail.floatVal;
    gradientStyleDetail.enabled = tuningAvailable;
    gradientStyleDetail.onChange = [&screen](SettingItem& self) {
        const int value = 25 + static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 150.f));
        self.floatVal = (value - 25) / 150.f;
        const int style = std::clamp(screen.backgroundGradientStyle(), 0,
                                     switchu::ui::kGradientStyleCount - 1);
        screen.setBackgroundGradientStyleTuningState(
            style,
            screen.backgroundGradientStyleSpeed(style),
            screen.backgroundGradientStyleIntensity(style),
            screen.backgroundGradientStyleScale(style),
            value,
            screen.backgroundGradientStyleCloseness(style),
            screen.backgroundGradientStyleVariation(style));
        screen.notifyBackgroundGradientStyleDetail(style, value);
    };
    tab.items.push_back(std::move(gradientStyleDetail));

    const std::size_t gradientStyleClosenessIndex = tab.items.size();
    SettingItem gradientStyleCloseness;
    gradientStyleCloseness.type = ItemType::Slider;
    gradientStyleCloseness.label = i18n.tr(
        "settings.backgrounds.gradient_style_closeness", "Pattern closeness");
    gradientStyleCloseness.description = i18n.tr(
        "settings.backgrounds.gradient_style_closeness_desc",
        "How tightly the selected style packs its features. 100% is the tuned "
        "spacing; lower spreads bands, rings, pools and filaments farther "
        "apart, higher draws them closer together. Each style keeps its own "
        "value.");
    gradientStyleCloseness.sliderSteps = 175;
    gradientStyleCloseness.valueBase = 25;
    gradientStyleCloseness.valueSpan = 175;
    gradientStyleCloseness.valueSuffix = "%";
    gradientStyleCloseness.hasReset = true;
    gradientStyleCloseness.resetValue = (100 - 25) / 175.f;
    gradientStyleCloseness.floatVal =
        (std::clamp(screen.backgroundGradientStyleCloseness(tuningStyle), 25, 200) - 25) / 175.f;
    gradientStyleCloseness.anim01 = gradientStyleCloseness.floatVal;
    gradientStyleCloseness.enabled = tuningAvailable;
    gradientStyleCloseness.onChange = [&screen](SettingItem& self) {
        const int value = 25 + static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 175.f));
        self.floatVal = (value - 25) / 175.f;
        const int style = std::clamp(screen.backgroundGradientStyle(), 0,
                                     switchu::ui::kGradientStyleCount - 1);
        screen.setBackgroundGradientStyleTuningState(
            style,
            screen.backgroundGradientStyleSpeed(style),
            screen.backgroundGradientStyleIntensity(style),
            screen.backgroundGradientStyleScale(style),
            screen.backgroundGradientStyleDetail(style),
            value,
            screen.backgroundGradientStyleVariation(style));
        screen.notifyBackgroundGradientStyleCloseness(style, value);
    };
    tab.items.push_back(std::move(gradientStyleCloseness));

    const std::size_t gradientStyleVariationIndex = tab.items.size();
    SettingItem gradientStyleVariation;
    gradientStyleVariation.type = ItemType::Slider;
    gradientStyleVariation.label = i18n.tr(
        "settings.backgrounds.gradient_style_variation", "Pattern variation");
    gradientStyleVariation.description = i18n.tr(
        "settings.backgrounds.gradient_style_variation_desc",
        "How irregular the selected style looks. 0% evens out the shapes, "
        "sizes, drift and twinkle; 100% is the tuned organic look; higher "
        "exaggerates the wobble, size differences and drift. Each style keeps "
        "its own value.");
    gradientStyleVariation.sliderSteps = 200;
    gradientStyleVariation.valueSpan = 200;
    gradientStyleVariation.valueSuffix = "%";
    gradientStyleVariation.hasReset = true;
    gradientStyleVariation.resetValue = 100 / 200.f;
    gradientStyleVariation.floatVal = std::clamp(
        screen.backgroundGradientStyleVariation(tuningStyle), 0, 200) / 200.f;
    gradientStyleVariation.anim01 = gradientStyleVariation.floatVal;
    gradientStyleVariation.enabled = tuningAvailable;
    gradientStyleVariation.onChange = [&screen](SettingItem& self) {
        const int value = static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 200.f));
        self.floatVal = value / 200.f;
        const int style = std::clamp(screen.backgroundGradientStyle(), 0,
                                     switchu::ui::kGradientStyleCount - 1);
        screen.setBackgroundGradientStyleTuningState(
            style,
            screen.backgroundGradientStyleSpeed(style),
            screen.backgroundGradientStyleIntensity(style),
            screen.backgroundGradientStyleScale(style),
            screen.backgroundGradientStyleDetail(style),
            screen.backgroundGradientStyleCloseness(style),
            value);
        screen.notifyBackgroundGradientStyleVariation(style, value);
    };
    tab.items.push_back(std::move(gradientStyleVariation));

    const std::size_t gradientColorCountIndex = tab.items.size();
    SettingItem gradientColorCount;
    gradientColorCount.type = ItemType::Selector;
    gradientColorCount.label = i18n.tr("settings.backgrounds.gradient_color_count",
                                       "Gradient colors");
    gradientColorCount.description = i18n.tr(
        "settings.backgrounds.gradient_color_count_desc",
        "How many colours build the background. 1 uses one colour as a clean "
        "background; 2 to 5 form the field ramp, and each pattern draws a "
        "cohesive subset of that palette.");
    gradientColorCount.options = {
        i18n.tr("settings.backgrounds.gradient_colors_1", "1 color"),
        i18n.tr("settings.backgrounds.gradient_colors_2", "2 colors"),
        i18n.tr("settings.backgrounds.gradient_colors_3", "3 colors"),
        i18n.tr("settings.backgrounds.gradient_colors_4", "4 colors"),
        i18n.tr("settings.backgrounds.gradient_colors_5", "5 colors"),
    };
    gradientColorCount.intVal = std::clamp(screen.backgroundGradientColorCount(),
                                           1, switchu::ui::kGradientColorSlots) - 1;
    gradientColorCount.enabled = screen.backgroundGradientAnimated();
    gradientColorCount.onChange = [&screen](SettingItem& self) {
        const int value = std::clamp(self.intVal, 0,
                                     switchu::ui::kGradientColorSlots - 1) + 1;
        screen.setBackgroundGradientState(screen.backgroundGradientAnimated(),
                                          screen.backgroundGradientColorA(),
                                          screen.backgroundGradientColorB(),
                                          screen.backgroundGradientColorC(),
                                          screen.backgroundGradientColorD(),
                                          screen.backgroundGradientColorE(),
                                          value,
                                          screen.backgroundGradientStyle());
        screen.notifyBackgroundGradientColorCount(value);
    };
    tab.items.push_back(std::move(gradientColorCount));

    std::vector<std::string> baseColorNames;
    std::vector<nxui::Color> baseColorSwatches;
    baseColorNames.push_back(i18n.tr("settings.backgrounds.gradient_base_auto",
                                     "Auto (Gradient color 1)"));
    const int autoBaseColor = std::clamp(screen.backgroundGradientColorA(), 1,
                                        switchu::ui::accent::count());
    baseColorSwatches.push_back(gradientSwatches[static_cast<std::size_t>(
        autoBaseColor - 1)]);
    baseColorNames.insert(baseColorNames.end(), gradientNames.begin(), gradientNames.end());
    baseColorSwatches.insert(baseColorSwatches.end(), gradientSwatches.begin(),
                             gradientSwatches.end());

    const std::size_t gradientBaseColorIndex = tab.items.size();
    SettingItem gradientBaseColor;
    gradientBaseColor.type = ItemType::Selector;
    gradientBaseColor.label = i18n.tr("settings.backgrounds.gradient_base",
                                      "Main background color");
    gradientBaseColor.description = i18n.tr(
        "settings.backgrounds.gradient_base_desc",
        "The colour the background is painted with. Auto uses Gradient color "
        "1 while animated and keeps it out of the moving pattern; static mode "
        "keeps the theme gradient. It is drawn "
        "above the accent field and below the moving pattern, so the main "
        "colour itself never drifts with the animation; Main color strength "
        "weights it against the field.");
    gradientBaseColor.options = baseColorNames;
    gradientBaseColor.swatches = baseColorSwatches;
    gradientBaseColor.intVal = std::clamp(screen.backgroundGradientBaseColor(), 0,
                                          switchu::ui::accent::count());
    gradientBaseColor.enabled = true;
    gradientBaseColor.onChange = [&screen](SettingItem& self) {
        const int value = std::clamp(self.intVal, 0,
                                     switchu::ui::accent::count());
        screen.setBackgroundGradientBaseState(value,
                                             screen.backgroundGradientBaseMix());
        screen.notifyBackgroundGradientBaseColor(value);
    };
    tab.items.push_back(std::move(gradientBaseColor));

    const std::size_t gradientBaseMixIndex = tab.items.size();
    SettingItem gradientBaseMix;
    gradientBaseMix.type = ItemType::Slider;
    gradientBaseMix.label = i18n.tr("settings.backgrounds.gradient_base_mix",
                                    "Main color strength");
    gradientBaseMix.description = i18n.tr(
        "settings.backgrounds.gradient_base_mix_desc",
        "How much of the main colour covers the accent field behind the "
        "pattern. 100% leaves the main colour as the entire background with "
        "only the moving accents on top; lower blends the accent field over it.");
    gradientBaseMix.sliderSteps = 100;
    gradientBaseMix.valueSpan = 100;
    gradientBaseMix.valueSuffix = "%";
    gradientBaseMix.hasReset = true;
    gradientBaseMix.resetValue = 1.f;
    gradientBaseMix.floatVal = std::clamp(screen.backgroundGradientBaseMix(),
                                          0, 100) / 100.f;
    gradientBaseMix.anim01 = gradientBaseMix.floatVal;
    gradientBaseMix.enabled = screen.backgroundGradientBaseColor() > 0 ||
                              screen.backgroundGradientAnimated();
    gradientBaseMix.onChange = [&screen](SettingItem& self) {
        const int mix = static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 100.f));
        screen.setBackgroundGradientBaseState(
            screen.backgroundGradientBaseColor(), mix);
        screen.notifyBackgroundGradientBaseMix(mix);
    };
    tab.items.push_back(std::move(gradientBaseMix));

    const std::size_t gradientAColorIndex = tab.items.size();
    SettingItem gradientA;
    gradientA.type = ItemType::Selector;
    gradientA.label = i18n.tr("settings.backgrounds.gradient_a",
                              "Gradient color 1");
    gradientA.description = i18n.tr("settings.backgrounds.gradient_a_desc",
        "First colour of the animated background and the base colour for the "
        "pattern styles. Pick a colour far from Gradient color 2 for a clearly "
        "visible sweep.");
    gradientA.options = gradientNames;
    gradientA.swatches = gradientSwatches;
    gradientA.intVal = std::clamp(screen.backgroundGradientColorA(), 1,
                                  switchu::ui::accent::count()) - 1;
    gradientA.enabled = screen.backgroundGradientAnimated() &&
                        screen.backgroundGradientColorCount() >= 1;
    gradientA.onChange = [&screen](SettingItem& self) {
        const int value = std::clamp(self.intVal, 0,
                                     switchu::ui::accent::count() - 1) + 1;
        screen.setBackgroundGradientState(screen.backgroundGradientAnimated(),
                                          value,
                                          screen.backgroundGradientColorB(),
                                          screen.backgroundGradientColorC(),
                                          screen.backgroundGradientColorD(),
                                          screen.backgroundGradientColorE(),
                                          screen.backgroundGradientColorCount(),
                                          screen.backgroundGradientStyle());
        screen.notifyBackgroundGradientColorA(value);
    };
    tab.items.push_back(std::move(gradientA));

    const std::size_t gradientBColorIndex = tab.items.size();
    SettingItem gradientB;
    gradientB.type = ItemType::Selector;
    gradientB.label = i18n.tr("settings.backgrounds.gradient_b",
                              "Gradient color 2");
    gradientB.description = i18n.tr("settings.backgrounds.gradient_b_desc",
        "Second colour of the animated background. The pattern blends this with "
        "Gradient color 1.");
    gradientB.options = gradientNames;
    gradientB.swatches = gradientSwatches;
    gradientB.intVal = std::clamp(screen.backgroundGradientColorB(), 1,
                                  switchu::ui::accent::count()) - 1;
    gradientB.enabled = screen.backgroundGradientAnimated() &&
                        screen.backgroundGradientColorCount() >= 2;
    gradientB.onChange = [&screen](SettingItem& self) {
        const int value = std::clamp(self.intVal, 0,
                                     switchu::ui::accent::count() - 1) + 1;
        screen.setBackgroundGradientState(screen.backgroundGradientAnimated(),
                                          screen.backgroundGradientColorA(),
                                          value,
                                          screen.backgroundGradientColorC(),
                                          screen.backgroundGradientColorD(),
                                          screen.backgroundGradientColorE(),
                                          screen.backgroundGradientColorCount(),
                                          screen.backgroundGradientStyle());
        screen.notifyBackgroundGradientColorB(value);
    };
    tab.items.push_back(std::move(gradientB));

    const std::size_t gradientCColorIndex = tab.items.size();
    SettingItem gradientC;
    gradientC.type = ItemType::Selector;
    gradientC.label = i18n.tr("settings.backgrounds.gradient_c",
                              "Gradient color 3");
    gradientC.description = i18n.tr("settings.backgrounds.gradient_c_desc",
        "Third colour, used when the gradient has three or more colours.");
    gradientC.options = gradientNames;
    gradientC.swatches = gradientSwatches;
    gradientC.intVal = std::clamp(screen.backgroundGradientColorC(), 1,
                                  switchu::ui::accent::count()) - 1;
    gradientC.enabled = screen.backgroundGradientAnimated() &&
                        screen.backgroundGradientColorCount() >= 3;
    gradientC.onChange = [&screen](SettingItem& self) {
        const int value = std::clamp(self.intVal, 0,
                                     switchu::ui::accent::count() - 1) + 1;
        screen.setBackgroundGradientState(screen.backgroundGradientAnimated(),
                                          screen.backgroundGradientColorA(),
                                          screen.backgroundGradientColorB(),
                                          value,
                                          screen.backgroundGradientColorD(),
                                          screen.backgroundGradientColorE(),
                                          screen.backgroundGradientColorCount(),
                                          screen.backgroundGradientStyle());
        screen.notifyBackgroundGradientColorC(value);
    };
    tab.items.push_back(std::move(gradientC));

    const std::size_t gradientDColorIndex = tab.items.size();
    SettingItem gradientD;
    gradientD.type = ItemType::Selector;
    gradientD.label = i18n.tr("settings.backgrounds.gradient_d",
                              "Gradient color 4");
    gradientD.description = i18n.tr("settings.backgrounds.gradient_d_desc",
        "Fourth colour, used when the gradient has four or more colours.");
    gradientD.options = gradientNames;
    gradientD.swatches = gradientSwatches;
    gradientD.intVal = std::clamp(screen.backgroundGradientColorD(), 1,
                                  switchu::ui::accent::count()) - 1;
    gradientD.enabled = screen.backgroundGradientAnimated() &&
                        screen.backgroundGradientColorCount() >= 4;
    gradientD.onChange = [&screen](SettingItem& self) {
        const int value = std::clamp(self.intVal, 0,
                                     switchu::ui::accent::count() - 1) + 1;
        screen.setBackgroundGradientState(screen.backgroundGradientAnimated(),
                                          screen.backgroundGradientColorA(),
                                          screen.backgroundGradientColorB(),
                                          screen.backgroundGradientColorC(),
                                          value,
                                          screen.backgroundGradientColorE(),
                                          screen.backgroundGradientColorCount(),
                                          screen.backgroundGradientStyle());
        screen.notifyBackgroundGradientColorD(value);
    };
    tab.items.push_back(std::move(gradientD));

    const std::size_t gradientEColorIndex = tab.items.size();
    SettingItem gradientE;
    gradientE.type = ItemType::Selector;
    gradientE.label = i18n.tr("settings.backgrounds.gradient_e",
                              "Gradient color 5");
    gradientE.description = i18n.tr("settings.backgrounds.gradient_e_desc",
        "Fifth colour, used when the gradient has five colours.");
    gradientE.options = gradientNames;
    gradientE.swatches = gradientSwatches;
    gradientE.intVal = std::clamp(screen.backgroundGradientColorE(), 1,
                                  switchu::ui::accent::count()) - 1;
    gradientE.enabled = screen.backgroundGradientAnimated() &&
                        screen.backgroundGradientColorCount() >= 5;
    gradientE.onChange = [&screen](SettingItem& self) {
        const int value = std::clamp(self.intVal, 0,
                                     switchu::ui::accent::count() - 1) + 1;
        screen.setBackgroundGradientState(screen.backgroundGradientAnimated(),
                                          screen.backgroundGradientColorA(),
                                          screen.backgroundGradientColorB(),
                                          screen.backgroundGradientColorC(),
                                          screen.backgroundGradientColorD(),
                                          value,
                                          screen.backgroundGradientColorCount(),
                                          screen.backgroundGradientStyle());
        screen.notifyBackgroundGradientColorE(value);
    };
    tab.items.push_back(std::move(gradientE));

    const std::size_t gradientSpecksIndex = tab.items.size();
    SettingItem gradientSpecks;
    gradientSpecks.type = ItemType::Toggle;
    gradientSpecks.label = i18n.tr("settings.backgrounds.gradient_specks",
                                   "Floating specks");
    gradientSpecks.description = i18n.tr(
        "settings.backgrounds.gradient_specks_desc",
        "Soft-focus motes of light drift through the background like dust in a "
        "projector beam, with layered halos, a gentle parallax and the "
        "occasional four-point sparkle. Choose a direction, or let Random give "
        "every mote its own sideways or gently diagonal heading. They sit above "
        "a wallpaper but behind the icons and text, and work with both the "
        "animated and static gradient.");
    gradientSpecks.boolVal = screen.backgroundGradientSpecks();
    gradientSpecks.anim01 = gradientSpecks.boolVal ? 1.f : 0.f;
    gradientSpecks.onChange = [&screen](SettingItem& self) {
        screen.setBackgroundGradientSpecksState(
            self.boolVal, screen.backgroundGradientSpeckAmount(),
            screen.backgroundGradientSpeckSpeed(),
            screen.backgroundGradientSpeckDirection(),
            screen.backgroundGradientSpeckRandomSize(),
            screen.backgroundGradientSpeckRandomGlow(),
            screen.backgroundGradientSpeckSize());
        screen.notifyBackgroundGradientSpecks(self.boolVal);
    };
    tab.items.push_back(std::move(gradientSpecks));

    const std::size_t gradientSpeckAmountIndex = tab.items.size();
    SettingItem gradientSpeckAmount;
    gradientSpeckAmount.type = ItemType::Slider;
    gradientSpeckAmount.label = i18n.tr("settings.backgrounds.speck_amount",
                                        "Speck density");
    gradientSpeckAmount.description = i18n.tr(
        "settings.backgrounds.speck_amount_desc",
        "How many motes are in the field. Low is a sparse drift; high fills the "
        "background with a fine, starry haze.");
    gradientSpeckAmount.sliderSteps = 100;
    gradientSpeckAmount.valueSpan = 100;
    gradientSpeckAmount.valueSuffix = "%";
    gradientSpeckAmount.hasReset = true;
    gradientSpeckAmount.resetValue = 0.55f;
    gradientSpeckAmount.floatVal =
        std::clamp(screen.backgroundGradientSpeckAmount(), 0, 100) / 100.f;
    gradientSpeckAmount.anim01 = gradientSpeckAmount.floatVal;
    gradientSpeckAmount.enabled = screen.backgroundGradientSpecks();
    gradientSpeckAmount.onChange = [&screen](SettingItem& self) {
        const int pct = static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 100.f));
        screen.setBackgroundGradientSpecksState(
            screen.backgroundGradientSpecks(), pct,
            screen.backgroundGradientSpeckSpeed(),
            screen.backgroundGradientSpeckDirection(),
            screen.backgroundGradientSpeckRandomSize(),
            screen.backgroundGradientSpeckRandomGlow(),
            screen.backgroundGradientSpeckSize());
        screen.notifyBackgroundGradientSpeckAmount(pct);
    };
    tab.items.push_back(std::move(gradientSpeckAmount));

    const std::size_t gradientSpeckSpeedIndex = tab.items.size();
    SettingItem gradientSpeckSpeed;
    gradientSpeckSpeed.type = ItemType::Slider;
    gradientSpeckSpeed.label = i18n.tr("settings.backgrounds.speck_speed",
                                       "Speck drift speed");
    gradientSpeckSpeed.description = i18n.tr(
        "settings.backgrounds.speck_speed_desc",
        "How quickly the motes travel and sway. Low reads as suspended dust; "
        "high adds a stronger current.");
    gradientSpeckSpeed.sliderSteps = 99;
    gradientSpeckSpeed.valueBase = 1;
    gradientSpeckSpeed.valueSpan = 99;
    gradientSpeckSpeed.valueSuffix = "%";
    gradientSpeckSpeed.hasReset = true;
    gradientSpeckSpeed.resetValue = (35 - 1) / 99.f;
    gradientSpeckSpeed.floatVal =
        (std::clamp(screen.backgroundGradientSpeckSpeed(), 1, 100) - 1) / 99.f;
    gradientSpeckSpeed.anim01 = gradientSpeckSpeed.floatVal;
    gradientSpeckSpeed.enabled = screen.backgroundGradientSpecks();
    gradientSpeckSpeed.onChange = [&screen](SettingItem& self) {
        const int pct = 1 + static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 99.f));
        screen.setBackgroundGradientSpecksState(
            screen.backgroundGradientSpecks(),
            screen.backgroundGradientSpeckAmount(), pct,
            screen.backgroundGradientSpeckDirection(),
            screen.backgroundGradientSpeckRandomSize(),
            screen.backgroundGradientSpeckRandomGlow(),
            screen.backgroundGradientSpeckSize());
        screen.notifyBackgroundGradientSpeckSpeed(pct);
    };
    tab.items.push_back(std::move(gradientSpeckSpeed));

    const std::size_t gradientSpeckSizeIndex = tab.items.size();
    SettingItem gradientSpeckSize;
    gradientSpeckSize.type = ItemType::Slider;
    gradientSpeckSize.label = i18n.tr("settings.backgrounds.speck_size",
                                      "Speck size");
    gradientSpeckSize.description = i18n.tr(
        "settings.backgrounds.speck_size_desc",
        "Scales every mote from fine dust to large soft orbs. This multiplies "
        "the per-mote random sizes, so the field keeps its size variation "
        "when Random speck size is on.");
    gradientSpeckSize.sliderSteps = 175;
    gradientSpeckSize.valueBase = 25;
    gradientSpeckSize.valueSpan = 175;
    gradientSpeckSize.valueSuffix = "%";
    gradientSpeckSize.hasReset = true;
    gradientSpeckSize.resetValue = (100 - 25) / 175.f;
    gradientSpeckSize.floatVal =
        (std::clamp(screen.backgroundGradientSpeckSize(), 25, 200) - 25) / 175.f;
    gradientSpeckSize.anim01 = gradientSpeckSize.floatVal;
    gradientSpeckSize.enabled = screen.backgroundGradientSpecks();
    gradientSpeckSize.onChange = [&screen](SettingItem& self) {
        const int pct = 25 + static_cast<int>(std::lround(
            std::clamp(self.floatVal, 0.f, 1.f) * 175.f));
        screen.setBackgroundGradientSpecksState(
            screen.backgroundGradientSpecks(),
            screen.backgroundGradientSpeckAmount(),
            screen.backgroundGradientSpeckSpeed(),
            screen.backgroundGradientSpeckDirection(),
            screen.backgroundGradientSpeckRandomSize(),
            screen.backgroundGradientSpeckRandomGlow(), pct);
        screen.notifyBackgroundGradientSpeckSize(pct);
    };
    tab.items.push_back(std::move(gradientSpeckSize));

    const std::size_t gradientSpeckDirectionIndex = tab.items.size();
    SettingItem gradientSpeckDirection;
    gradientSpeckDirection.type = ItemType::Selector;
    gradientSpeckDirection.label = i18n.tr("settings.backgrounds.speck_direction",
                                            "Speck direction");
    gradientSpeckDirection.description = i18n.tr(
        "settings.backgrounds.speck_direction_desc",
        "Which way the motes travel. Up and Down send them vertically; Left "
        "and Right send them across the screen. Random gives each mote a "
        "different sideways-or-diagonal heading and never makes it move "
        "straight up or down.");
    gradientSpeckDirection.options = {
        i18n.tr("settings.backgrounds.speck_dir_up", "Up"),
        i18n.tr("settings.backgrounds.speck_dir_down", "Down"),
        i18n.tr("settings.backgrounds.speck_dir_left", "Left"),
        i18n.tr("settings.backgrounds.speck_dir_right", "Right"),
        i18n.tr("settings.backgrounds.speck_dir_random", "Random"),
    };
    gradientSpeckDirection.intVal =
        std::clamp(screen.backgroundGradientSpeckDirection(), 0, 4);
    gradientSpeckDirection.enabled = screen.backgroundGradientSpecks();
    gradientSpeckDirection.onChange = [&screen](SettingItem& self) {
        const int direction = std::clamp(self.intVal, 0, 4);
        self.intVal = direction;
        screen.setBackgroundGradientSpecksState(
            screen.backgroundGradientSpecks(),
            screen.backgroundGradientSpeckAmount(),
            screen.backgroundGradientSpeckSpeed(), direction,
            screen.backgroundGradientSpeckRandomSize(),
            screen.backgroundGradientSpeckRandomGlow(),
            screen.backgroundGradientSpeckSize());
        screen.notifyBackgroundGradientSpeckDirection(direction);
    };
    tab.items.push_back(std::move(gradientSpeckDirection));

    const std::size_t gradientSpeckRandomSizeIndex = tab.items.size();
    SettingItem gradientSpeckRandomSize;
    gradientSpeckRandomSize.type = ItemType::Toggle;
    gradientSpeckRandomSize.label = i18n.tr(
        "settings.backgrounds.speck_random_size", "Random speck size");
    gradientSpeckRandomSize.description = i18n.tr(
        "settings.backgrounds.speck_random_size_desc",
        "Vary each mote's size. Turn this off to give every mote the same "
        "size while keeping the bokeh, medium and fine glow shapes.");
    gradientSpeckRandomSize.boolVal =
        screen.backgroundGradientSpeckRandomSize();
    gradientSpeckRandomSize.anim01 = gradientSpeckRandomSize.boolVal ? 1.f : 0.f;
    gradientSpeckRandomSize.enabled = screen.backgroundGradientSpecks();
    gradientSpeckRandomSize.onChange = [&screen](SettingItem& self) {
        screen.setBackgroundGradientSpecksState(
            screen.backgroundGradientSpecks(),
            screen.backgroundGradientSpeckAmount(),
            screen.backgroundGradientSpeckSpeed(),
            screen.backgroundGradientSpeckDirection(), self.boolVal,
            screen.backgroundGradientSpeckRandomGlow(),
            screen.backgroundGradientSpeckSize());
        screen.notifyBackgroundGradientSpeckRandomSize(self.boolVal);
    };
    tab.items.push_back(std::move(gradientSpeckRandomSize));

    const std::size_t gradientSpeckRandomGlowIndex = tab.items.size();
    SettingItem gradientSpeckRandomGlow;
    gradientSpeckRandomGlow.type = ItemType::Toggle;
    gradientSpeckRandomGlow.label = i18n.tr(
        "settings.backgrounds.speck_random_glow", "Random speck glow");
    gradientSpeckRandomGlow.description = i18n.tr(
        "settings.backgrounds.speck_random_glow_desc",
        "Vary each mote's brightness, halo spread and twinkle. Turn this off "
        "for a steady, uniform glow across the field.");
    gradientSpeckRandomGlow.boolVal =
        screen.backgroundGradientSpeckRandomGlow();
    gradientSpeckRandomGlow.anim01 = gradientSpeckRandomGlow.boolVal ? 1.f : 0.f;
    gradientSpeckRandomGlow.enabled = screen.backgroundGradientSpecks();
    gradientSpeckRandomGlow.onChange = [&screen](SettingItem& self) {
        screen.setBackgroundGradientSpecksState(
            screen.backgroundGradientSpecks(),
            screen.backgroundGradientSpeckAmount(),
            screen.backgroundGradientSpeckSpeed(),
            screen.backgroundGradientSpeckDirection(),
            screen.backgroundGradientSpeckRandomSize(), self.boolVal,
            screen.backgroundGradientSpeckSize());
        screen.notifyBackgroundGradientSpeckRandomGlow(self.boolVal);
    };
    tab.items.push_back(std::move(gradientSpeckRandomGlow));

    SettingItem lookSection;
    lookSection.type = ItemType::Section;
    lookSection.label = i18n.tr("settings.backgrounds.look_section", "Wallpaper look");
    tab.items.push_back(std::move(lookSection));

    auto addLookInt = [&tab, &screen](std::string label, int* target, int lo, int hi,
                                      std::string suffix, std::string description,
                                      int reset) {
        SettingItem item;
        item.type = ItemType::Slider;
        item.label = std::move(label);
        item.description = std::move(description);
        item.valueBase = lo;
        item.valueSpan = hi - lo;
        item.valueSuffix = suffix;
        item.sliderSteps = hi - lo;
        item.floatVal = (static_cast<float>(*target) - lo) / static_cast<float>(hi - lo);
        item.anim01 = item.floatVal;
        item.hasReset = true;
        item.resetValue = (static_cast<float>(reset) - lo) / static_cast<float>(hi - lo);
        item.onChange = [&screen, target, lo, hi](SettingItem& self) {
            const int value = lo + static_cast<int>(std::lround(
                std::clamp(self.floatVal, 0.f, 1.f) * static_cast<float>(hi - lo)));
            *target = std::clamp(value, lo, hi);
            screen.notifyStyleChanged();
        };
        tab.items.push_back(std::move(item));
    };

    addLookInt(i18n.tr("settings.style.wallpaper_blur", "Soften"),
               &screen.m_wallpaperBlurPx, 0, 16, "px",
               i18n.tr("settings.style.wallpaper_blur_desc",
                       "Softens the wallpaper so foreground tiles read more clearly."), 0);
    addLookInt(i18n.tr("settings.style.wallpaper_sat", "Saturation"),
               &screen.m_wallpaperSaturationPct, 0, 150, "%",
               i18n.tr("settings.style.wallpaper_sat_desc",
                       "Below 100% drains colour; above 100% adds a light accent boost."), 100);
    addLookInt(i18n.tr("settings.style.wallpaper_sharpness", "Sharpness"),
               &screen.m_wallpaperSharpnessPct, 0, 100, "%",
               i18n.tr("settings.style.wallpaper_sharpness_desc",
                       "Unsharp detail on the still wallpaper. 0 leaves the art untouched."), 0);
    addLookInt(i18n.tr("settings.style.wallpaper_vibrance", "Vibrance"),
               &screen.m_wallpaperVibrancePct, 0, 100, "%",
               i18n.tr("settings.style.wallpaper_vibrance_desc",
                       "Lifts muted colours more than already-vivid ones. 0 is neutral."), 0);
    addLookInt(i18n.tr("settings.style.wallpaper_noise", "Noise"),
               &screen.m_wallpaperNoisePct, 0, 100, "%",
               i18n.tr("settings.style.wallpaper_noise_desc",
                       "Adds fine film grain to the still wallpaper. 0 is clean."), 0);
    addLookInt(i18n.tr("settings.style.wallpaper_tint", "Backdrop tint"),
               &screen.m_backdropTintPct, 0, 100, "%",
               i18n.tr("settings.style.wallpaper_tint_desc",
                       "Lays the theme's accent colour over the wallpaper."), 0);

    const std::array<std::size_t, switchu::ui::kGradientColorSlots> gradientColorIndexes {
        gradientAColorIndex, gradientBColorIndex, gradientCColorIndex,
        gradientDColorIndex, gradientEColorIndex };

    // Keep the live wallpaper filename and animation state in sync while the
    // chooser is open on top of this tab. Drift and speck controls are
    // meaningless while their parent effect is off, so grey them out rather
    // than letting them move with nothing to control.
    tab.onUpdate = [gradientToggleIndex, gradientStyleIndex,
                    gradientTuningTargetIndex, gradientStyleSpeedIndex,
                    gradientStyleIntensityIndex, gradientStyleScaleIndex,
                    gradientStyleDetailIndex, gradientStyleClosenessIndex,
                    gradientStyleVariationIndex,
                    gradientColorCountIndex, gradientBaseColorIndex,
                    gradientBaseMixIndex, gradientColorIndexes,
                    gradientSpecksIndex, gradientSpeckAmountIndex,
                    gradientSpeckSpeedIndex, gradientSpeckSizeIndex,
                    gradientSpeckDirectionIndex,
                    gradientSpeckRandomSizeIndex,
                    gradientSpeckRandomGlowIndex](
                       SettingsScreen::Tab& current, TabbedOverlayScreen& base) {
        if (current.items.size() <= gradientColorIndexes.back())
            return;
        auto& settings = static_cast<SettingsScreen&>(base);
        const std::string name = wallpaperLabel(settings.wallpaperPath());
        if (current.items[1].infoText != name)
            current.items[1].infoText = name;
        current.items[3].enabled = settings.wallpaperAnimated();
        const bool on = settings.backgroundDrift();
        if (current.items[11].boolVal != on) {
            current.items[11].boolVal = on;
            current.items[11].anim01 = on ? 1.f : 0.f;
        }
        current.items[12].enabled = on;
        const bool gradientOn = settings.backgroundGradientAnimated();
        if (current.items[gradientToggleIndex].boolVal != gradientOn) {
            current.items[gradientToggleIndex].boolVal = gradientOn;
            current.items[gradientToggleIndex].anim01 = gradientOn ? 1.f : 0.f;
        }
        const int style = std::clamp(settings.backgroundGradientStyle(), 0,
                                     switchu::ui::kGradientStyleCount - 1);
        const auto& styleNames = current.items[gradientStyleIndex].options;
        if (style < static_cast<int>(styleNames.size()))
            current.items[gradientTuningTargetIndex].infoText =
                styleNames[static_cast<std::size_t>(style)];
        const int colorCount = std::clamp(settings.backgroundGradientColorCount(),
                                          1, switchu::ui::kGradientColorSlots);
        current.items[gradientStyleIndex].enabled = gradientOn;
        current.items[gradientColorCountIndex].enabled = gradientOn;
        if (current.items[gradientStyleIndex].intVal != style)
            current.items[gradientStyleIndex].intVal = style;
        if (current.items[gradientColorCountIndex].intVal != colorCount - 1)
            current.items[gradientColorCountIndex].intVal = colorCount - 1;
        // Tuning follows the selected style, so switching styles shows that
        // style's own values instead of carrying the previous ones over.
        const bool tuningEnabled = gradientOn && colorCount > 1;
        current.items[gradientStyleSpeedIndex].enabled = tuningEnabled;
        current.items[gradientStyleIntensityIndex].enabled = tuningEnabled;
        current.items[gradientStyleScaleIndex].enabled = tuningEnabled;
        current.items[gradientStyleDetailIndex].enabled = tuningEnabled;
        current.items[gradientStyleClosenessIndex].enabled = tuningEnabled;
        current.items[gradientStyleVariationIndex].enabled = tuningEnabled;
        current.items[gradientStyleSpeedIndex].floatVal =
            (std::clamp(settings.backgroundGradientStyleSpeed(style), 25, 200) - 25) / 175.f;
        current.items[gradientStyleIntensityIndex].floatVal =
            std::clamp(settings.backgroundGradientStyleIntensity(style), 0, 150) / 150.f;
        current.items[gradientStyleScaleIndex].floatVal =
            (std::clamp(settings.backgroundGradientStyleScale(style), 50, 200) - 50) / 150.f;
        current.items[gradientStyleDetailIndex].floatVal =
            (std::clamp(settings.backgroundGradientStyleDetail(style), 25, 175) - 25) / 150.f;
        current.items[gradientStyleClosenessIndex].floatVal =
            (std::clamp(settings.backgroundGradientStyleCloseness(style), 25, 200) - 25) / 175.f;
        current.items[gradientStyleVariationIndex].floatVal =
            std::clamp(settings.backgroundGradientStyleVariation(style), 0, 200) / 200.f;
        const int baseColor =
            std::clamp(settings.backgroundGradientBaseColor(), 0,
                       switchu::ui::accent::count());
        const int baseMix = std::clamp(settings.backgroundGradientBaseMix(), 0, 100);
        current.items[gradientBaseColorIndex].enabled = true;
        current.items[gradientBaseColorIndex].intVal = baseColor;
        // The Auto entry previews Gradient color 1. PS3 can seed that colour
        // while this tab is open, so refresh the swatch as well as the rows.
        if (!current.items[gradientBaseColorIndex].swatches.empty()) {
            const int autoColor = std::clamp(
                settings.backgroundGradientColorA(), 1,
                switchu::ui::accent::count());
            current.items[gradientBaseColorIndex].swatches[0] =
                switchu::ui::accent::colorFor(autoColor);
        }
        current.items[gradientBaseMixIndex].enabled = baseColor > 0 || gradientOn;
        current.items[gradientBaseMixIndex].floatVal = baseMix / 100.f;
        const std::array<int, switchu::ui::kGradientColorSlots> gradientColors {
            settings.backgroundGradientColorA(),
            settings.backgroundGradientColorB(),
            settings.backgroundGradientColorC(),
            settings.backgroundGradientColorD(),
            settings.backgroundGradientColorE() };
        for (std::size_t i = 0; i < gradientColorIndexes.size(); ++i) {
            current.items[gradientColorIndexes[i]].enabled =
                gradientOn && static_cast<int>(i) < colorCount;
            // PS3 seeds its starting palette from the style callback; refresh
            // these rows so the picker shows the colours that were applied.
            current.items[gradientColorIndexes[i]].intVal = std::clamp(
                gradientColors[i], 1, switchu::ui::accent::count()) - 1;
        }
        if (current.items.size() <= gradientSpeckRandomGlowIndex)
            return;
        const bool specksOn = settings.backgroundGradientSpecks();
        if (current.items[gradientSpecksIndex].boolVal != specksOn) {
            current.items[gradientSpecksIndex].boolVal = specksOn;
            current.items[gradientSpecksIndex].anim01 = specksOn ? 1.f : 0.f;
        }
        const int speckAmount =
            std::clamp(settings.backgroundGradientSpeckAmount(), 0, 100);
        const int speckSpeed =
            std::clamp(settings.backgroundGradientSpeckSpeed(), 1, 100);
        const int speckSize =
            std::clamp(settings.backgroundGradientSpeckSize(), 25, 200);
        const int speckDirection =
            std::clamp(settings.backgroundGradientSpeckDirection(), 0, 4);
        const bool speckRandomSize = settings.backgroundGradientSpeckRandomSize();
        const bool speckRandomGlow = settings.backgroundGradientSpeckRandomGlow();
        const bool specksEditable = specksOn;
        current.items[gradientSpeckAmountIndex].enabled = specksEditable;
        current.items[gradientSpeckSpeedIndex].enabled = specksEditable;
        current.items[gradientSpeckSizeIndex].enabled = specksEditable;
        current.items[gradientSpeckDirectionIndex].enabled = specksEditable;
        current.items[gradientSpeckRandomSizeIndex].enabled = specksEditable;
        current.items[gradientSpeckRandomGlowIndex].enabled = specksEditable;
        current.items[gradientSpeckAmountIndex].floatVal = speckAmount / 100.f;
        current.items[gradientSpeckSpeedIndex].floatVal = (speckSpeed - 1) / 99.f;
        current.items[gradientSpeckSizeIndex].floatVal = (speckSize - 25) / 175.f;
        current.items[gradientSpeckDirectionIndex].intVal = speckDirection;
        if (current.items[gradientSpeckRandomSizeIndex].boolVal !=
            speckRandomSize) {
            current.items[gradientSpeckRandomSizeIndex].boolVal = speckRandomSize;
            current.items[gradientSpeckRandomSizeIndex].anim01 =
                speckRandomSize ? 1.f : 0.f;
        }
        if (current.items[gradientSpeckRandomGlowIndex].boolVal !=
            speckRandomGlow) {
            current.items[gradientSpeckRandomGlowIndex].boolVal = speckRandomGlow;
            current.items[gradientSpeckRandomGlowIndex].anim01 =
                speckRandomGlow ? 1.f : 0.f;
        }
    };

    return tab;
}
