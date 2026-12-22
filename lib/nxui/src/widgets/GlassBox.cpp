#include <nxui/widgets/GlassBox.hpp>
#include <nxui/core/Renderer.hpp>
#include <algorithm>
#include <cmath>

namespace nxui {

void GlassBox::onRender(Renderer& ren) {
    if (m_scale < 0.01f) return;

    Rect r = m_rect;
    if (std::abs(m_scale - 1.f) > 0.001f) {
        float w = r.width  * m_scale;
        float h = r.height * m_scale;
        r.x += (r.width  - w) * 0.5f;
        r.y += (r.height - h) * 0.5f;
        r.width  = w;
        r.height = h;
    }

    float op = m_opacity * m_panelOpacity;
    float radius = std::max(0.f, m_radius);

    // Main translucent body.
    ren.drawRoundedRect(r, m_base.withAlpha(m_base.a * op), radius);

    // Subtle inner glow.
    Rect inner = r.shrunk(1.f);
    ren.drawRoundedRect(inner,
                        m_base.withAlpha(m_base.a * 0.25f * op),
                        std::max(0.f, radius - 1.f));

    if (m_highlight.a > 0.01f) {
        // Rim light lives on the lit top edge only. Draw it as one short bar
        // instead of a clipped outline: a clip push/pop flushes the whole
        // batch twice per box, which is costly when a list has many rows.
        const float inset = std::min(radius, r.width * 0.25f);
        const float barW = r.width - inset * 2.f;
        const float barH = std::min(2.f, std::max(0.f, r.height - 2.f));
        if (barW > 0.5f && barH > 0.1f) {
            ren.drawRoundedRect({r.x + inset, r.y + 1.f, barW, barH},
                                m_highlight.withAlpha(m_highlight.a * 0.65f * op),
                                std::min(1.f, barH * 0.5f));
        }
    }

    // Glossy rim.
    if (m_borderW > 0.f)
        ren.drawRoundedRectOutline(r, m_border.withAlpha(m_border.a * op),
                                   radius, m_borderW);

    // Box::onRender does nothing, but children are rendered by Widget::render
}

} // namespace nxui
