#include "SettingItemWidgets.hpp"
#include "widgets/ActionButton.hpp"

#include <nxui/core/Renderer.hpp>
#include <nxui/widgets/Label.hpp>
#include <nxui/widgets/GlassBox.hpp>
#include <nxui/widgets/GlassWidget.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include "ui/ChromeTokens.hpp"
#include "ui/TextFit.hpp"

namespace chrome = switchu::ui::chrome;

namespace settings::widgets {

namespace {

constexpr size_t kFitCacheLimit = 512;

std::unordered_map<std::string, std::string> g_fitCache;

std::string fitCacheKey(nxui::Font* font, const std::string& text, float scale, float maxWidth) {
    return std::to_string((std::uintptr_t)font)
         + "\n" + std::to_string(font ? font->revision() : 0)
         + "\n" + std::to_string((int)std::lround(maxWidth * 4.f))
         + "\n" + std::to_string((int)std::lround(scale * 1000.f))
         + "\n" + text;
}

std::string fitTextToWidthUncached(nxui::Font* font, const std::string& text,
                                   float scale, float maxWidth) {
    return switchu::ui::text::ellipsize(font, text, maxWidth, scale);
}

// Returns a fitted string, using a cache to avoid repeated measurements of the same text.
std::string fitTextToWidth(nxui::Font* font, const std::string& text, float scale, float maxWidth) {
    if (!font || text.empty() || maxWidth <= 4.f)
        return {};

    std::string key = fitCacheKey(font, text, scale, maxWidth);
    auto cached = g_fitCache.find(key);
    if (cached != g_fitCache.end())
        return cached->second;

    std::string result = fitTextToWidthUncached(font, text, scale, maxWidth);
    if (g_fitCache.size() >= kFitCacheLimit)
        g_fitCache.clear();
    g_fitCache.emplace(std::move(key), result);
    return result;
}

class LoadingSpinnerWidget final : public nxui::Box {
public:
    explicit LoadingSpinnerWidget(const SettingWidgetContext& ctx)
        : nxui::Box(nxui::Axis::ROW)
        , m_ctx(ctx) {
    }

protected:
    void onUpdate(float dt) override {
        m_angle += dt * 5.4f;
        constexpr float kTwoPi = 6.28318530718f;
        if (m_angle >= kTwoPi)
            m_angle = std::fmod(m_angle, kTwoPi);
    }

    void onRender(nxui::Renderer& ren) override {
        if (!isVisible() || opacity() <= 0.01f)
            return;

        const nxui::Theme* theme = (m_ctx.theme && *m_ctx.theme) ? *m_ctx.theme : nullptr;
        nxui::Color accent = theme ? theme->cursorNormal : nxui::Color::white();
        nxui::Color trail = theme ? theme->textSecondary : nxui::Color(0.8f, 0.8f, 0.8f, 1.f);

        nxui::Rect r = rect();
        nxui::Vec2 center = {r.x + r.width * 0.5f, r.y + r.height * 0.5f};
        float outerRadius = std::max(6.f, std::min(r.width, r.height) * 0.5f - 1.5f);
        float innerRadius = outerRadius * 0.42f;
        constexpr int kSpokes = 10;
        constexpr float kStep = 6.28318530718f / (float)kSpokes;

        for (int i = 0; i < kSpokes; ++i) {
            float angle = m_angle + kStep * (float)i;
            float weight = 1.f - ((float)i / (float)kSpokes);
            nxui::Color spoke(
                trail.r + (accent.r - trail.r) * weight,
                trail.g + (accent.g - trail.g) * weight,
                trail.b + (accent.b - trail.b) * weight,
                (0.16f + 0.72f * weight) * opacity());

            nxui::Vec2 inner = {
                center.x + std::cos(angle) * innerRadius,
                center.y + std::sin(angle) * innerRadius,
            };
            nxui::Vec2 outer = {
                center.x + std::cos(angle) * outerRadius,
                center.y + std::sin(angle) * outerRadius,
            };

            ren.drawLine(inner, outer, spoke, 2.2f - 0.9f * ((float)i / (float)kSpokes));
        }

        ren.drawCircle(center, std::max(1.8f, innerRadius * 0.16f), accent.withAlpha(0.30f * opacity()), 18);
    }

private:
    SettingWidgetContext m_ctx;
    float m_angle = 0.f;
};

class SettingRowBase : public nxui::Box {
public:
    SettingRowBase(SettingsScreen::SettingItem& item, const SettingWidgetContext& ctx)
        : nxui::Box(nxui::Axis::ROW)
        , m_item(item)
        , m_ctx(ctx) {
        m_left = std::make_shared<nxui::Box>(nxui::Axis::COLUMN);
        addChild(m_left);

        m_label = std::make_shared<nxui::Label>(item.label);
        m_label->setMultiline(item.wrapLabel);
        m_label->setScale(chrome::kTypeTitle);
        m_label->setHAlign(nxui::Label::HAlign::Left);
        m_label->setVAlign(nxui::Label::VAlign::Top);
        m_left->addChild(m_label);

        m_desc = std::make_shared<nxui::Label>(item.description);
        // Start hidden so screens that never enable descriptions never render
        // it; syncCommon only flips visibility on an actual state change.
        m_desc->setVisible(false);
        m_desc->setScale(chrome::kTypeRow);
        m_desc->setHAlign(nxui::Label::HAlign::Left);
        m_desc->setVAlign(nxui::Label::VAlign::Top);
        m_left->addChild(m_desc);

        m_preview = std::make_shared<nxui::Label>("");
        m_preview->setScale(1.f);
        m_preview->setHAlign(nxui::Label::HAlign::Right);
        m_preview->setVAlign(nxui::Label::VAlign::Center);
        m_preview->setVisible(false);
        addChild(m_preview);

        m_right = std::make_shared<nxui::Box>(nxui::Axis::ROW);
        addChild(m_right);
    }

protected:
    void onUpdate(float dt) override {
        (void)dt;
    }

    void onRender(nxui::Renderer& ren) override {
        prepareLayout();
        nxui::Box::onRender(ren);
    }

    virtual float preferredRightWidth(float rowWidth) const {
        (void)rowWidth;
        return 0.f;
    }

    virtual void syncRight(const nxui::Rect& rightRect) {
        (void)rightRect;
    }

    nxui::Font* font() const {
        return (m_ctx.font && *m_ctx.font) ? *m_ctx.font : nullptr;
    }

    nxui::Font* smallFont() const {
        return (m_ctx.smallFont && *m_ctx.smallFont) ? *m_ctx.smallFont : nullptr;
    }

    const nxui::Theme* theme() const {
        return (m_ctx.theme && *m_ctx.theme) ? *m_ctx.theme : nullptr;
    }

    void prepareLayout() {
        syncCommon();

        nxui::Rect row = rect();
        const float indent = std::max(0, m_item.indentLevel) * kIndentStep;
        const bool isSection = (m_item.type == SettingsScreen::ItemType::Section);
        float innerX = row.x + kHorizontalInset + indent
            + (isSection ? 14.f : 0.f);
        float innerW = std::max(0.f, row.width - kHorizontalInset * 2.f - indent
                                     - (isSection ? 14.f : 0.f));
        // Keep the selector pill at a normal width even when a preview sits beside it.
        float rightW = m_right->isVisible()
            ? std::clamp(preferredRightWidth(row.width), 0.f, innerW)
            : 0.f;
        if (m_item.previewFont && !m_item.previewText.empty() && rightW > 0.f)
            rightW = std::min(rightW, 178.f);

        // Inline sample before the control: [label] [12:34] [dropdown]
        const bool showPreview = m_item.previewFont && !m_item.previewText.empty();
        float previewW = 0.f;
        if (showPreview) {
            bool previewChanged = m_cachedPreviewWidth < 0.f;
            if (m_item.previewFont != m_cachedPreviewFont) {
                m_cachedPreviewFont = m_item.previewFont;
                m_preview->setFont(m_item.previewFont);
                previewChanged = true;
            }
            if (m_cachedPreviewText != m_item.previewText) {
                m_cachedPreviewText = m_item.previewText;
                m_preview->setText(m_cachedPreviewText);
                previewChanged = true;
            }
            // Clock-font rows carry a live preview; measuring its sample text on
            // every frame forced a full font layout per visible row.
            if (previewChanged) {
                const nxui::Vec2 psz = m_item.previewFont->measure(m_item.previewText);
                m_cachedPreviewWidth = std::clamp(psz.x + 8.f, 88.f, 140.f);
            }
            previewW = m_cachedPreviewWidth;
        }

        float usedTrailing = 0.f;
        if (previewW > 0.f) usedTrailing += previewW;
        if (rightW > 0.f) usedTrailing += rightW;
        if (previewW > 0.f && rightW > 0.f) usedTrailing += kColumnGap;
        if (usedTrailing > 0.f) usedTrailing += kColumnGap;

        float leftW = std::max(0.f, innerW - usedTrailing);

        nxui::Rect leftRect = {innerX, row.y, leftW, row.height};
        float cursorX = innerX + leftW;
        if (usedTrailing > 0.f)
            cursorX += kColumnGap;

        nxui::Rect previewRect = {cursorX, row.y, previewW, row.height};
        if (previewW > 0.f)
            cursorX += previewW + kColumnGap;
        nxui::Rect rightRect = {cursorX, row.y, rightW, row.height};

        m_left->setRect(leftRect);
        m_right->setRect(rightRect);

        if (m_cachedShowDesc && smallFont()) {
            // Fitting builds a cache key and measures the string; only redo it
            // when the description, font or column width actually moves.
            if (smallFont() != m_cachedFitDescFont
                || std::abs(m_cachedFitDescWidth - leftRect.width) > 0.25f
                || m_cachedFitDescSource != m_item.description) {
                m_cachedFitDescFont = smallFont();
                m_cachedFitDescWidth = leftRect.width;
                m_cachedFitDescSource = m_item.description;
                const std::string fitted = fitTextToWidth(
                    smallFont(), m_item.description, 0.78f, leftRect.width);
                if (fitted != m_displayedDescription) {
                    m_displayedDescription = fitted;
                    m_desc->setText(m_displayedDescription);
                    m_descMeasure = m_desc->measureText();
                }
            }
        }

        if (m_item.wrapLabel) {
            const float wrapWidth = std::max(1.f, leftRect.width);
            if (m_cachedWrapDirty || std::abs(m_cachedWrapWidth - wrapWidth) > 0.25f) {
                m_cachedWrapDirty = false;
                m_cachedWrapWidth = wrapWidth;
                m_labelMeasure = m_label->measureWrappedText(wrapWidth);
            }
        }

        float totalTextH = m_labelMeasure.y;
        if (m_cachedShowDesc)
            totalTextH += kLabelGap + m_descMeasure.y;
        float textTop = leftRect.y + std::max(0.f, (leftRect.height - totalTextH) * 0.5f);

        m_label->setRect({leftRect.x, textTop, leftRect.width, m_labelMeasure.y});
        if (m_cachedShowDesc) {
            m_desc->setRect({leftRect.x, textTop + m_labelMeasure.y + kLabelGap,
                             leftRect.width, m_descMeasure.y});
        } else {
            m_desc->setRect({leftRect.x, textTop, leftRect.width, 0.f});
        }

        if (showPreview) {
            m_preview->setVisible(true);
            m_preview->setOpacity(contentOpacity());
            if (const nxui::Theme* rowTheme = theme())
                m_preview->setTextColor(rowTheme->textPrimary);
            m_preview->setRect(previewRect);
        } else {
            m_preview->setVisible(false);
            m_preview->setRect({innerX, row.y, 0.f, 0.f});
        }

        syncRight(rightRect);
    }

    void syncCommon() {
        nxui::Font* rowFont = font();
        nxui::Font* rowSmallFont = smallFont();
        const nxui::Theme* rowTheme = theme();
        const bool isSection = (m_item.type == SettingsScreen::ItemType::Section);
        const bool showDesc = m_ctx.showDescriptions
            && !m_item.description.empty() && !isSection;
        const float labelScale = isSection ? chrome::kTypeSection : chrome::kTypeTitle;

        if (rowFont != m_cachedFont) {
            m_cachedFont = rowFont;
            m_cachedWrapDirty = true;
            if (rowFont)
                m_label->setFont(rowFont);
            m_labelMeasure = m_label->measureText();
        }
        if (rowSmallFont != m_cachedSmallFont) {
            m_cachedSmallFont = rowSmallFont;
            if (rowSmallFont)
                m_desc->setFont(rowSmallFont);
            m_descMeasure = m_desc->measureText();
        }

        if (m_cachedLabelText != m_item.label) {
            m_cachedLabelText = m_item.label;
            m_cachedWrapDirty = true;
            m_label->setText(m_cachedLabelText);
            m_labelMeasure = m_label->measureText();
        }
        if (m_cachedDescText != m_item.description) {
            m_cachedDescText = m_item.description;
            m_displayedDescription.clear();
            m_desc->setText(m_cachedDescText);
            m_descMeasure = m_desc->measureText();
        }
        if (m_cachedShowDesc != showDesc) {
            m_cachedShowDesc = showDesc;
            m_desc->setVisible(showDesc);
        }
        if (std::abs(m_cachedLabelScale - labelScale) > 0.001f) {
            m_cachedLabelScale = labelScale;
            m_cachedWrapDirty = true;
            m_label->setScale(labelScale);
            m_labelMeasure = m_label->measureText();
        }

        if (rowTheme != m_cachedTheme || isSection != m_cachedIsSection
            || m_item.enabled != m_cachedEnabled) {
            m_cachedTheme = rowTheme;
            m_cachedIsSection = isSection;
            m_cachedEnabled = m_item.enabled;
            if (rowTheme) {
                const bool muted = isSection || !m_item.enabled;
                m_label->setTextColor(muted ? rowTheme->textSecondary : rowTheme->textPrimary);
                m_desc->setTextColor(rowTheme->textSecondary);
            }
        }

        const float contentAlpha = opacity() * (m_item.enabled ? 1.f : 0.42f)
            * (isSection ? 0.86f : 1.f);
        m_label->setOpacity(contentAlpha);
        m_desc->setOpacity(contentAlpha);
    }

    float contentOpacity() const {
        return opacity() * (m_item.enabled ? 1.f : 0.42f);
    }

    SettingsScreen::SettingItem& m_item;
    SettingWidgetContext m_ctx;

    std::shared_ptr<nxui::Box> m_left;
    std::shared_ptr<nxui::Box> m_right;
    std::shared_ptr<nxui::Label> m_label;
    std::shared_ptr<nxui::Label> m_desc;
    std::shared_ptr<nxui::Label> m_preview;

private:
    static constexpr float kHorizontalInset = 10.f;
    static constexpr float kColumnGap = 12.f;
    static constexpr float kLabelGap = 2.f;
    static constexpr float kIndentStep = 28.f;

    nxui::Font* m_cachedFont = nullptr;
    nxui::Font* m_cachedSmallFont = nullptr;
    nxui::Font* m_cachedPreviewFont = nullptr;
    const nxui::Theme* m_cachedTheme = nullptr;
    std::string m_cachedLabelText;
    std::string m_cachedDescText;
    std::string m_cachedPreviewText;
    std::string m_displayedDescription;
    float m_cachedLabelScale = -1.f;
    bool m_cachedShowDesc = false;
    bool m_cachedIsSection = false;
    bool m_cachedEnabled = true;
    nxui::Vec2 m_labelMeasure = {0.f, 0.f};
    nxui::Vec2 m_descMeasure = {0.f, 0.f};
    float m_cachedPreviewWidth = -1.f;
    nxui::Font* m_cachedFitDescFont = nullptr;
    float m_cachedFitDescWidth = -1.f;
    std::string m_cachedFitDescSource;
    float m_cachedWrapWidth = -1.f;
    bool m_cachedWrapDirty = true;
};

class SectionRowWidget final : public SettingRowBase {
public:
    using SettingRowBase::SettingRowBase;
protected:
    void syncRight(const nxui::Rect&) override {
        m_right->setVisible(false);
    }

    void onRender(nxui::Renderer& ren) override {
        if (const nxui::Theme* rowTheme = theme(); rowTheme && opacity() > 0.01f) {
            const nxui::Rect r = rect();
            const float h = std::max(12.f, std::min(18.f, r.height - 14.f));
            ren.drawRoundedRect({r.x + 14.f, r.y + (r.height - h) * 0.5f, 3.f, h},
                                rowTheme->cursorNormal.withAlpha(0.62f * opacity()),
                                1.5f);
        }
        SettingRowBase::onRender(ren);
    }
};

class InfoRowWidget final : public SettingRowBase {
public:
    InfoRowWidget(SettingsScreen::SettingItem& item, const SettingWidgetContext& ctx)
        : SettingRowBase(item, ctx) {
        m_value = std::make_shared<nxui::Label>(item.infoText);
        m_value->setScale(chrome::kTypeRow);
        m_value->setHAlign(nxui::Label::HAlign::Right);
        m_value->setVAlign(nxui::Label::VAlign::Center);
        m_right->addChild(m_value);
    }
protected:
    float preferredRightWidth(float rowWidth) const override {
        if (m_item.infoText.empty()) return 0.f;
        return std::clamp(rowWidth * 0.34f, 190.f, 280.f);
    }

    void syncRight(const nxui::Rect& rightRect) override {
        nxui::Font* rowSmallFont = smallFont();
        const nxui::Theme* rowTheme = theme();

        if (rowSmallFont != m_cachedValueFont) {
            m_cachedValueFont = rowSmallFont;
            if (rowSmallFont)
                m_value->setFont(rowSmallFont);
        }
        if (rowTheme != m_cachedValueTheme && rowTheme) {
            m_cachedValueTheme = rowTheme;
            m_value->setTextColor(rowTheme->textSecondary);
        }
        // Fitting shapes text and builds a cache key; only redo it when the
        // value, the font or the column width actually changes.
        if (rowSmallFont != m_cachedFitFont
            || std::abs(m_cachedFitWidth - rightRect.width) > 0.25f
            || m_cachedFitSource != m_item.infoText) {
            m_cachedFitFont = rowSmallFont;
            m_cachedFitWidth = rightRect.width;
            m_cachedFitSource = m_item.infoText;
            const std::string fitted = fitTextToWidth(
                rowSmallFont, m_item.infoText, chrome::kTypeRow, rightRect.width);
            if (m_cachedValueText != fitted) {
                m_cachedValueText = fitted;
                m_value->setText(m_cachedValueText);
            }
        }
        m_value->setOpacity(opacity());
        m_value->setRect(rightRect);
    }
private:
    std::shared_ptr<nxui::Label> m_value;
    nxui::Font* m_cachedValueFont = nullptr;
    const nxui::Theme* m_cachedValueTheme = nullptr;
    std::string m_cachedValueText;
    nxui::Font* m_cachedFitFont = nullptr;
    float m_cachedFitWidth = -1.f;
    std::string m_cachedFitSource;
};

class ToggleRowWidget final : public SettingRowBase {
public:
    ToggleRowWidget(SettingsScreen::SettingItem& item, const SettingWidgetContext& ctx)
        : SettingRowBase(item, ctx) {
        m_track = std::make_shared<nxui::GlassBox>(nxui::Axis::ROW);
        m_track->setSize(64.f, 32.f);
        m_track->setPadding(4.f);
        m_track->setAlignItems(nxui::AlignItems::CENTER);
        m_track->setJustifyContent(nxui::JustifyContent::FLEX_START);
        m_track->setCornerRadius(chrome::kRadiusPill);
        m_track->setBorderWidth(0.f);

        m_knob = std::make_shared<nxui::GlassBox>();
        m_knob->setSize(24.f, 24.f);
        m_knob->setCornerRadius(chrome::kRadiusPill);
        m_knob->setBorderWidth(0.f);

        m_track->addChild(m_knob);
        m_right->addChild(m_track);
    }
protected:
    float preferredRightWidth(float rowWidth) const override {
        return std::clamp(rowWidth * 0.34f, 190.f, 280.f);
    }

    void syncRight(const nxui::Rect& rightRect) override {
        const nxui::Theme* rowTheme = theme();

        float t = std::clamp(m_item.anim01, 0.f, 1.f);
        if (rowTheme) {
            // Follow the theme accent instead of a hardcoded green so the
            // toggle matches the sliders, focus ring and tab accent.
            nxui::Color offC = nxui::Color::lerp(rowTheme->panelBase,
                                                 rowTheme->textSecondary,
                                                 chrome::kControlOffMix);
            nxui::Color onC = rowTheme->cursorNormal;
            nxui::Color bg = nxui::Color(
                offC.r + (onC.r - offC.r) * t,
                offC.g + (onC.g - offC.g) * t,
                offC.b + (onC.b - offC.b) * t,
                1.f
            );
            const float a = contentOpacity();
            m_track->setBaseColor(bg.withAlpha(a));
            m_knob->setBaseColor(nxui::Color(1.f, 1.f, 1.f, a));
        }
        const float travel = 64.f - 8.f - 24.f;
        nxui::Rect trackRect = {
            rightRect.right() - 64.f,
            rightRect.y + (rightRect.height - 32.f) * 0.5f,
            64.f,
            32.f
        };
        m_track->setRect(trackRect);
        // Knob swells a little mid-travel, then settles to its resting size.
        const float bump = 4.f * t * (1.f - t);
        const float knobSize = 24.f + 2.6f * bump;
        const float knobCx = trackRect.x + 4.f + 12.f + travel * t;
        const float knobCy = trackRect.y + 16.f;
        m_knob->setCornerRadius(knobSize * 0.5f);
        m_knob->setRect({
            knobCx - knobSize * 0.5f,
            knobCy - knobSize * 0.5f,
            knobSize,
            knobSize
        });
    }

    void onRender(nxui::Renderer& ren) override {
        SettingRowBase::onRender(ren);
        const nxui::Theme* rowTheme = theme();
        if (!rowTheme || opacity() <= 0.01f)
            return;
        const float t = std::clamp(m_item.anim01, 0.f, 1.f);
        const float glow = std::sin(t * 3.14159265f);
        const float alpha = (0.10f * t + 0.24f * glow) * contentOpacity();
        if (alpha <= 0.01f)
            return;
        const nxui::Rect track = m_track->rect().expanded(2.f + 2.f * glow);
        ren.drawRoundedRectOutline(track,
                                   rowTheme->cursorNormal.withAlpha(alpha),
                                   track.height * 0.5f, 1.5f);
    }
private:
    std::shared_ptr<nxui::GlassBox> m_track;
    std::shared_ptr<nxui::GlassBox> m_knob;
};

class SliderRowWidget final : public SettingRowBase {
public:
    SliderRowWidget(SettingsScreen::SettingItem& item, const SettingWidgetContext& ctx)
        : SettingRowBase(item, ctx) {
        m_track = std::make_shared<nxui::GlassBox>(nxui::Axis::ROW);
        m_track->setAlignItems(nxui::AlignItems::CENTER);
        m_track->setJustifyContent(nxui::JustifyContent::FLEX_START);
        m_track->setGap(0.f);
        m_track->setPadding(0.f);
        m_track->setCornerRadius(chrome::kRadiusIndicator);
        m_track->setBorderWidth(0.f);

        m_fill = std::make_shared<nxui::GlassBox>();
        m_fill->setCornerRadius(chrome::kRadiusIndicator);
        m_fill->setBorderWidth(0.f);
        m_track->addChild(m_fill);

        m_knob = std::make_shared<nxui::GlassBox>();
        m_knob->setSize(kKnobW, kKnobW);
        m_knob->setCornerRadius(kKnobW * 0.5f);
        m_knob->setBorderWidth(0.f);
        m_track->addChild(m_knob);

        m_pct = std::make_shared<nxui::Label>("0%");
        m_pct->setScale(chrome::kTypeRow);
        m_pct->setHAlign(nxui::Label::HAlign::Right);
        m_pct->setVAlign(nxui::Label::VAlign::Center);
        m_pct->setMarginLeft(10.f);

        m_right->addChild(m_track);
        m_right->addChild(m_pct);
    }

protected:
    float preferredRightWidth(float rowWidth) const override {
        return std::clamp(rowWidth * 0.34f, 190.f, 280.f);
    }

    void syncRight(const nxui::Rect& rightRect) override {
        nxui::Font* rowSmallFont = smallFont();
        const nxui::Theme* rowTheme = theme();

        float t = std::clamp(m_item.anim01, 0.f, 1.f);
        // "120 Hz" needs more room than a bare percentage.
        float pctW = m_item.valueLabels.empty() ? 44.f : 58.f;
        float trackW = std::clamp(rightRect.width - pctW - 10.f, 110.f, 260.f);

        float fillW = (trackW - kKnobW) * t;

        nxui::Rect pctRect = {
            rightRect.right() - pctW,
            rightRect.y,
            pctW,
            rightRect.height
        };
        nxui::Rect trackRect = {
            pctRect.x - 10.f - trackW,
            rightRect.y + (rightRect.height - 14.f) * 0.5f,
            trackW,
            14.f
        };

        if (rowTheme) {
            m_track->setBaseColor(nxui::Color::lerp(
                rowTheme->panelBase, rowTheme->textSecondary,
                chrome::kControlTrackMix).withAlpha(
                    chrome::kControlTrackAlpha * opacity()));
            m_fill->setBaseColor(rowTheme->cursorNormal.withAlpha(
                chrome::kControlFillAlpha * opacity()));
            m_knob->setBaseColor(nxui::Color(1.f, 1.f, 1.f, opacity()));
            m_pct->setTextColor(rowTheme->textPrimary);
        }

        // std::to_string allocates; rebuilding the label every frame for every
        // visible slider was pure garbage once the value had settled.
        if (std::abs(t - m_cachedSliderT) > 0.0005f
            || m_cachedInfoText != m_item.infoText) {
            m_cachedSliderT = t;
            m_cachedInfoText = m_item.infoText;
            const int pct = (int)std::round(t * 100.f);
            std::string pctText;
            if (!m_item.infoText.empty()) {
                pctText = m_item.infoText;
            } else if (!m_item.valueLabels.empty()) {
                const int last = static_cast<int>(m_item.valueLabels.size()) - 1;
                const int idx = std::clamp(
                    static_cast<int>(std::lround(t * static_cast<float>(last))), 0, last);
                pctText = m_item.valueLabels[static_cast<std::size_t>(idx)];
            } else if (m_item.valueSpan != 0) {
                const int value = m_item.valueBase
                    + static_cast<int>(std::lround(t * static_cast<float>(m_item.valueSpan)));
                pctText = (m_item.valueSigned && value > 0 ? "+" : "")
                    + std::to_string(value) + m_item.valueSuffix;
            } else {
                pctText = std::to_string(pct) + "%";
            }
            if (pctText != m_cachedPctText) {
                m_cachedPctText = pctText;
                m_pct->setText(m_cachedPctText);
            }
        }
        if (rowSmallFont != m_cachedPctFont) {
            m_cachedPctFont = rowSmallFont;
            if (rowSmallFont)
                m_pct->setFont(rowSmallFont);
        }

        if (rowTheme) {
            const bool modified = m_item.hasReset
                && std::abs(t - m_item.resetValue) > 0.005f;
            m_pct->setTextColor(modified ? rowTheme->cursorNormal
                                         : rowTheme->textPrimary);
        }

        m_track->setRect(trackRect);
        m_fill->setRect({trackRect.x, trackRect.y + (trackRect.height - kFillH) * 0.5f, fillW, kFillH});
        m_knob->setRect({trackRect.x + fillW, trackRect.y + (trackRect.height - kKnobW) * 0.5f, kKnobW, kKnobW});
        m_pct->setOpacity(opacity());
        m_pct->setRect(pctRect);
    }

private:
    static constexpr float kKnobW = 18.f;
    static constexpr float kFillH = 10.f;

    std::shared_ptr<nxui::GlassBox> m_track;
    std::shared_ptr<nxui::GlassBox> m_fill;
    std::shared_ptr<nxui::GlassBox> m_knob;
    std::shared_ptr<nxui::Label> m_pct;
    nxui::Font* m_cachedPctFont = nullptr;
    std::string m_cachedPctText;
    float m_cachedSliderT = -1.f;
    std::string m_cachedInfoText;
};

class ProgressRowWidget final : public SettingRowBase {
public:
    ProgressRowWidget(SettingsScreen::SettingItem& item, const SettingWidgetContext& ctx)
        : SettingRowBase(item, ctx) {
        m_spinner = std::make_shared<LoadingSpinnerWidget>(ctx);
        m_spinner->setSize(26.f, 26.f);

        m_track = std::make_shared<nxui::GlassBox>(nxui::Axis::ROW);
        m_track->setAlignItems(nxui::AlignItems::CENTER);
        m_track->setJustifyContent(nxui::JustifyContent::FLEX_START);
        m_track->setGap(0.f);
        m_track->setPadding(0.f);
        m_track->setCornerRadius(chrome::kRadiusIndicator);
        m_track->setBorderWidth(0.f);

        m_fill = std::make_shared<nxui::GlassBox>();
        m_fill->setCornerRadius(chrome::kRadiusIndicator);
        m_fill->setBorderWidth(0.f);
        m_track->addChild(m_fill);

        m_pct = std::make_shared<nxui::Label>("0%");
        m_pct->setScale(chrome::kTypeRow);
        m_pct->setHAlign(nxui::Label::HAlign::Right);
        m_pct->setVAlign(nxui::Label::VAlign::Center);
        m_pct->setMarginLeft(10.f);

        m_right->addChild(m_spinner);
        m_right->addChild(m_track);
        m_right->addChild(m_pct);
    }
protected:
    float preferredRightWidth(float rowWidth) const override {
        return std::clamp(rowWidth * 0.34f, 190.f, 280.f);
    }

    void syncRight(const nxui::Rect& rightRect) override {
        nxui::Font* rowSmallFont = smallFont();
        const nxui::Theme* rowTheme = theme();

        bool indeterminate = m_item.floatVal < 0.f;
        m_spinner->setVisible(indeterminate);
        m_track->setVisible(!indeterminate);
        m_pct->setVisible(!indeterminate);

        if (indeterminate) {
            m_spinner->setRect({
                rightRect.right() - 26.f,
                rightRect.y + (rightRect.height - 26.f) * 0.5f,
                26.f,
                26.f
            });
            return;
        }

        float t = std::clamp(m_item.floatVal, 0.f, 1.f);
        float pctW = 44.f;
        float trackW = std::clamp(rightRect.width - pctW - 10.f, 110.f, 260.f);
        float fillW = trackW * t;

        nxui::Rect pctRect = {
            rightRect.right() - pctW,
            rightRect.y,
            pctW,
            rightRect.height
        };
        nxui::Rect trackRect = {
            pctRect.x - 10.f - trackW,
            rightRect.y + (rightRect.height - 12.f) * 0.5f,
            trackW,
            12.f
        };

        if (rowTheme) {
            m_track->setBaseColor(nxui::Color::lerp(
                rowTheme->panelBase, rowTheme->textSecondary,
                chrome::kControlTrackMix).withAlpha(
                    chrome::kControlTrackAlpha * opacity()));
            m_fill->setBaseColor(rowTheme->cursorNormal.withAlpha(
                chrome::kControlFillAlpha * opacity()));
            m_pct->setTextColor(rowTheme->textPrimary);
        }

        if (std::abs(t - m_cachedProgressT) > 0.0005f) {
            m_cachedProgressT = t;
            const int pct = (int)std::round(t * 100.f);
            std::string pctText = std::to_string(pct) + "%";
            if (pctText != m_cachedPctText) {
                m_cachedPctText = pctText;
                m_pct->setText(m_cachedPctText);
            }
        }
        if (rowSmallFont != m_cachedPctFont) {
            m_cachedPctFont = rowSmallFont;
            if (rowSmallFont)
                m_pct->setFont(rowSmallFont);
        }

        m_track->setRect(trackRect);
        m_fill->setRect({trackRect.x, trackRect.y, fillW, trackRect.height});
        m_pct->setOpacity(opacity());
        m_pct->setRect(pctRect);
    }

private:
    std::shared_ptr<LoadingSpinnerWidget> m_spinner;
    std::shared_ptr<nxui::GlassBox> m_track;
    std::shared_ptr<nxui::GlassBox> m_fill;
    std::shared_ptr<nxui::Label> m_pct;
    nxui::Font* m_cachedPctFont = nullptr;
    std::string m_cachedPctText;
    float m_cachedProgressT = -1.f;
};

class SelectorRowWidget final : public SettingRowBase {
public:
    SelectorRowWidget(SettingsScreen::SettingItem& item, const SettingWidgetContext& ctx)
        : SettingRowBase(item, ctx) {
        m_pill = std::make_shared<nxui::GlassBox>(nxui::Axis::ROW);
        m_pill->setPadding(8.f, 12.f, 8.f, 12.f);
        m_pill->setAlignItems(nxui::AlignItems::CENTER);
        m_pill->setJustifyContent(nxui::JustifyContent::SPACE_BETWEEN);
        m_pill->setCornerRadius(chrome::kRadiusControl);

        m_value = std::make_shared<nxui::Label>("");
        m_value->setScale(chrome::kTypeRow);
        m_value->setGrow(1.f);
        m_value->setHAlign(nxui::Label::HAlign::Left);
        m_value->setVAlign(nxui::Label::VAlign::Center);

        // Colour chip shown when the row carries swatches. Lives inside the
        // pill so it reads as part of the value, not a separate control.
        m_swatch = std::make_shared<nxui::GlassBox>();
        m_swatch->setCornerRadius(chrome::nested(chrome::kRadiusControl, 2.f));
        m_swatch->setBorderWidth(1.f);
        m_swatch->setVisible(false);
        m_pill->addChild(m_swatch);
        m_pill->addChild(m_value);
        m_right->addChild(m_pill);
    }
protected:
    float preferredRightWidth(float rowWidth) const override {
        return std::clamp(rowWidth * 0.34f, 190.f, 280.f);
    }

    void syncRight(const nxui::Rect& rightRect) override {
        nxui::Font* rowSmallFont = smallFont();
        const nxui::Theme* rowTheme = theme();

        int idx = std::clamp(m_item.intVal, 0, std::max(0, (int)m_item.options.size() - 1));
        float w = std::max(160.f, rightRect.width);
        float h = std::max(34.f, rect().height - 24.f);
        nxui::Rect pillRect = {
            rightRect.right() - w,
            rightRect.y + (rightRect.height - h) * 0.5f,
            w,
            h
        };

        static const std::string kEmptyOption;
        const std::string& sourceText = m_item.options.empty()
            ? kEmptyOption : m_item.options[idx];
        const bool optionOff = !m_item.options.empty()
            && !m_item.optionEnabled(idx);
        const bool hasSwatch = idx >= 0 && idx < (int)m_item.swatches.size();
        const float textX = pillRect.x + (hasSwatch ? 12.f + 14.f + 8.f : 12.f);
        // Keep the fitted value clear of the chevron at the right edge.
        const float fitWidth = std::max(0.f, pillRect.right() - 30.f - textX);
        if (rowSmallFont != m_cachedFitFont
            || std::abs(m_cachedFitWidth - fitWidth) > 0.25f
            || m_cachedFitSource != sourceText) {
            m_cachedFitFont = rowSmallFont;
            m_cachedFitWidth = fitWidth;
            m_cachedFitSource = sourceText;
            m_cachedValueText = fitTextToWidth(rowSmallFont, sourceText, chrome::kTypeRow, fitWidth);
            m_value->setText(m_cachedValueText);
        }
        if (rowSmallFont != m_cachedFont) {
            m_cachedFont = rowSmallFont;
            if (rowSmallFont)
                m_value->setFont(rowSmallFont);
        }
        const float openT = std::clamp(m_item.anim01, 0.f, 1.f);
        const float openEase = openT * openT * (3.f - 2.f * openT);
        if (rowTheme) {
            // Quiet value capsule that warms to the accent while its list is open.
            m_pill->setBaseColor(rowTheme->panelBase.withAlpha(
                (optionOff ? 0.12f : (0.24f + 0.12f * openEase)) * opacity()));
            const nxui::Color pillEdge = nxui::Color::lerp(
                rowTheme->panelBorder, rowTheme->cursorNormal, openEase);
            m_pill->setBorderColor(pillEdge.withAlpha(
                (optionOff ? 0.16f : (0.28f + 0.30f * openEase)) * opacity()));
            m_value->setTextColor(optionOff ? rowTheme->textSecondary
                                            : rowTheme->textPrimary);
        }
        const float chipSize = 14.f;

        m_pill->setRect(pillRect);
        if (hasSwatch) {
            m_swatch->setBaseColor(m_item.swatches[(std::size_t)idx].withAlpha(opacity()));
            if (rowTheme)
                m_swatch->setBorderColor(rowTheme->panelBorder.withAlpha(0.55f * opacity()));
            m_swatch->setRect({pillRect.x + 12.f,
                               pillRect.y + (pillRect.height - chipSize) * 0.5f,
                               chipSize, chipSize});
            m_swatch->setOpacity(opacity());
            m_swatch->setVisible(true);
        } else {
            m_swatch->setVisible(false);
        }
        m_value->setOpacity(opacity() * (optionOff ? 0.50f : 1.f));
        m_value->setRect({textX, pillRect.y,
                          std::max(0.f, pillRect.right() - 30.f - textX),
                          pillRect.height});
    }

    void onRender(nxui::Renderer& ren) override {
        SettingRowBase::onRender(ren);
        if (const nxui::Theme* rowTheme = theme();
            rowTheme && m_pill && opacity() > 0.01f) {
            const int idx = std::clamp(m_item.intVal, 0, std::max(
                0, (int)m_item.options.size() - 1));
            const bool optionOff = !m_item.options.empty()
                && !m_item.optionEnabled(idx);
            const nxui::Vec2 c{m_pill->rect().right() - 15.f,
                               m_pill->rect().center().y};
            const nxui::Color ink = rowTheme->textSecondary.withAlpha(
                (optionOff ? 0.32f : 0.72f) * contentOpacity());
            // Chevron turns from right to down as its option list opens.
            const float openT = std::clamp(m_item.anim01, 0.f, 1.f);
            const float turn = openT * openT * (3.f - 2.f * openT);
            auto mix = [turn](const nxui::Vec2& a, const nxui::Vec2& b) {
                return nxui::Vec2{a.x + (b.x - a.x) * turn,
                                  a.y + (b.y - a.y) * turn};
            };
            const nxui::Vec2 a = mix({c.x - 3.5f, c.y - 3.f},
                                     {c.x - 3.f, c.y - 3.5f});
            const nxui::Vec2 m = mix({c.x + 0.5f, c.y},
                                     {c.x, c.y + 0.5f});
            const nxui::Vec2 b = mix({c.x - 3.5f, c.y + 3.f},
                                     {c.x + 3.f, c.y - 3.5f});
            ren.drawLine(a, m, ink, 1.4f);
            ren.drawLine(m, b, ink, 1.4f);
        }
    }

private:
    std::shared_ptr<nxui::GlassBox> m_pill;
    std::shared_ptr<nxui::GlassBox> m_swatch;
    std::shared_ptr<nxui::Label> m_value;
    nxui::Font* m_cachedFont = nullptr;
    std::string m_cachedValueText;
    nxui::Font* m_cachedFitFont = nullptr;
    float m_cachedFitWidth = -1.f;
    std::string m_cachedFitSource;
};

class ActionRowWidget final : public SettingRowBase {
public:
    ActionRowWidget(SettingsScreen::SettingItem& item, const SettingWidgetContext& ctx)
        : SettingRowBase(item, ctx) {
        m_secondaryBtn = std::make_shared<ActionButton>();
        m_secondaryBtn->setCornerRadius(chrome::kRadiusControl);
        m_secondaryLabel = std::make_shared<nxui::Label>(item.secondaryButtonLabel);
        m_secondaryLabel->setScale(chrome::kTypeTitle);
        m_secondaryLabel->setHAlign(nxui::Label::HAlign::Center);
        m_secondaryLabel->setVAlign(nxui::Label::VAlign::Center);
        m_secondaryLabel->setGrow(1.f);
        m_secondaryBtn->addChild(m_secondaryLabel);
        m_right->addChild(m_secondaryBtn);

        m_btn = std::make_shared<ActionButton>();
        m_btn->setCornerRadius(chrome::kRadiusControl);
        m_btnLabel = std::make_shared<nxui::Label>(item.effectiveButtonLabel());
        m_btnLabel->setScale(chrome::kTypeRow);
        m_btnLabel->setHAlign(nxui::Label::HAlign::Center);
        m_btnLabel->setVAlign(nxui::Label::VAlign::Center);
        m_btnLabel->setGrow(1.f);
        m_btn->addChild(m_btnLabel);
        m_right->addChild(m_btn);
    }
protected:
    float preferredRightWidth(float rowWidth) const override {
        if (!m_item.secondaryButtonLabel.empty())
            return std::max(220.f, rowWidth * 0.48f);
        return std::max(160.f, rowWidth * 0.42f);
    }

    void syncRight(const nxui::Rect& rightRect) override {
        nxui::Font* rowSmallFont = smallFont();
        const nxui::Theme* rowTheme = theme();
        const float alpha = contentOpacity();
        const bool hasSecondary = !m_item.secondaryButtonLabel.empty();

        if (rowSmallFont != m_cachedLabelFont) {
            m_cachedLabelFont = rowSmallFont;
            if (rowSmallFont) {
                m_btnLabel->setFont(rowSmallFont);
                m_secondaryLabel->setFont(rowSmallFont);
            }
        }
        const std::string& buttonText = m_item.effectiveButtonLabel();
        if (m_cachedButtonText != buttonText) {
            m_cachedButtonText = buttonText;
            m_btnLabel->setText(m_cachedButtonText);
        }
        if (m_cachedSecondaryText != m_item.secondaryButtonLabel) {
            m_cachedSecondaryText = m_item.secondaryButtonLabel;
            m_secondaryLabel->setText(m_cachedSecondaryText);
        }

        m_secondaryBtn->setVisible(hasSecondary);
        m_secondaryLabel->setVisible(hasSecondary);

        float btnH = std::max(30.f, rect().height - 16.f);
        float primaryW = std::max(120.f, std::min(rightRect.width * (hasSecondary ? 0.58f : 1.f),
                                                   rect().width * 0.28f));
        float secondaryW = hasSecondary ? std::max(48.f, std::min(64.f, rightRect.width * 0.22f)) : 0.f;
        constexpr float kBtnGap = 8.f;
        float totalW = primaryW + (hasSecondary ? secondaryW + kBtnGap : 0.f);
        if (totalW > rightRect.width) {
            const float scale = rightRect.width / std::max(1.f, totalW);
            primaryW *= scale;
            secondaryW *= scale;
            totalW = rightRect.width;
        }

        // Select on the left, × on the right of the pair.
        nxui::Rect secondaryRect = {
            rightRect.right() - secondaryW,
            rightRect.y + (rightRect.height - btnH) * 0.5f,
            secondaryW,
            btnH
        };
        nxui::Rect primaryRect = {
            hasSecondary ? secondaryRect.x - kBtnGap - primaryW
                         : rightRect.right() - primaryW,
            rightRect.y + (rightRect.height - btnH) * 0.5f,
            primaryW,
            btnH
        };

        // Single-button rows keep the normal full-row focus treatment (card +
        // cursor). Dual-button rows light only the focused Select/× control.
        const bool primaryFocused = hasSecondary && m_item.contentFocused
            && m_item.actionButtonFocus == 0;
        const bool secondaryFocused = hasSecondary && m_item.contentFocused
            && m_item.actionButtonFocus == 1;

        m_btn->setTheme(rowTheme);
        m_btn->setVisualState(alpha, primaryFocused ? 1.f : 0.f, 1.f);
        m_btn->setRect(primaryRect);
        m_btnLabel->setOpacity(alpha);
        if (rowTheme)
            m_btnLabel->setTextColor(rowTheme->textPrimary);
        m_btnLabel->setRect({primaryRect.x + 10.f, primaryRect.y + 4.f,
                             std::max(0.f, primaryRect.width - 20.f),
                             std::max(0.f, primaryRect.height - 8.f)});
        m_item.primaryHit = primaryRect;

        if (hasSecondary) {
            m_secondaryBtn->setTheme(rowTheme);
            m_secondaryBtn->setVisualState(alpha, secondaryFocused ? 1.f : 0.f, 1.f);
            m_secondaryBtn->setRect(secondaryRect);
            m_secondaryLabel->setOpacity(alpha);
            if (rowTheme)
                m_secondaryLabel->setTextColor(rowTheme->textPrimary);
            m_secondaryLabel->setRect({secondaryRect.x + 4.f, secondaryRect.y + 4.f,
                                       std::max(0.f, secondaryRect.width - 8.f),
                                       std::max(0.f, secondaryRect.height - 8.f)});
            m_item.secondaryHit = secondaryRect;
        } else {
            m_item.secondaryHit = {};
        }
    }
private:
    std::shared_ptr<ActionButton> m_btn;
    std::shared_ptr<nxui::Label> m_btnLabel;
    std::shared_ptr<ActionButton> m_secondaryBtn;
    std::shared_ptr<nxui::Label> m_secondaryLabel;
    nxui::Font* m_cachedLabelFont = nullptr;
    std::string m_cachedButtonText;
    std::string m_cachedSecondaryText;
};

}

std::shared_ptr<nxui::Box> createSettingItemWidget(SettingsScreen::SettingItem& item,
                                                    const SettingWidgetContext& ctx) {
    using IT = SettingsScreen::ItemType;
    switch (item.type) {
        case IT::Section:     return std::make_shared<SectionRowWidget>(item, ctx);
        case IT::Info:        return std::make_shared<InfoRowWidget>(item, ctx);
        case IT::Toggle:      return std::make_shared<ToggleRowWidget>(item, ctx);
        case IT::Slider:      return std::make_shared<SliderRowWidget>(item, ctx);
        case IT::Progress:    return std::make_shared<ProgressRowWidget>(item, ctx);
        case IT::Selector:    return std::make_shared<SelectorRowWidget>(item, ctx);
        case IT::Action:      return std::make_shared<ActionRowWidget>(item, ctx);
        default:              return std::make_shared<InfoRowWidget>(item, ctx);
    }
}

}
