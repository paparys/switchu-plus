#include "LocalImagePickerScreen.hpp"

#include "../ui/ChromeTokens.hpp"
#include "../ui/DrawChrome.hpp"
#include "../core/LocalIconImage.hpp"

#include <nxui/core/Renderer.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <system_error>

namespace {
constexpr const char* kDefaultIconDir = "sdmc:/config/SwitchU/game_icons";
constexpr const char* kSdRoot = "sdmc:/";
constexpr std::size_t kMaxDirectoryEntries = 1500;
constexpr float kRowHeight = 54.f;
constexpr float kRowGap = 8.f;
constexpr int kPreviewMaxSide = 512;

std::string lowerExtension(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string::npos
        || (slash != std::string::npos && dot < slash))
        return {};
    std::string ext = path.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

bool supportedImage(const std::string& path) {
    const std::string ext = lowerExtension(path);
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg"
        || ext == ".bmp" || ext == ".gif";
}

std::string lowerName(const std::string& value) {
    std::string out = value;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string trimTrailingSlash(std::string path) {
    while (path.size() > 1 && path.back() == '/' && path != kSdRoot)
        path.pop_back();
    return path;
}

// Same binary-search ellipsis used by the game options sheet: shortens UTF-8
// text to fit without splitting a codepoint.
std::string ellipsize(nxui::Font* font, const std::string& text,
                      float maxWidth, float scale) {
    if (!font || maxWidth <= 1.f || font->measure(text).x * scale <= maxWidth)
        return text;
    std::vector<std::size_t> bounds;
    bounds.reserve(text.size() + 1);
    for (std::size_t i = 0; i < text.size();) {
        bounds.push_back(i);
        const unsigned char c = static_cast<unsigned char>(text[i]);
        std::size_t step = 1;
        if ((c & 0xE0u) == 0xC0u) step = 2;
        else if ((c & 0xF0u) == 0xE0u) step = 3;
        else if ((c & 0xF8u) == 0xF0u) step = 4;
        i += std::min(step, text.size() - i);
    }
    bounds.push_back(text.size());
    const std::string tail = "...";
    std::size_t lo = 0;
    std::size_t hi = bounds.size() - 1;
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo + 1) / 2;
        if (font->measure(text.substr(0, bounds[mid]) + tail).x * scale <= maxWidth)
            lo = mid;
        else
            hi = mid - 1;
    }
    return text.substr(0, bounds[lo]) + tail;
}

nxui::Rect containRect(float width, float height, const nxui::Rect& area) {
    if (width <= 0.f || height <= 0.f)
        return area;
    const float scale = std::min(area.width / width, area.height / height);
    const float w = width * scale;
    const float h = height * scale;
    return {area.x + (area.width - w) * 0.5f,
            area.y + (area.height - h) * 0.5f, w, h};
}
} // namespace

LocalImagePickerScreen::LocalImagePickerScreen(nxui::GpuDevice& gpu,
                                               nxui::Renderer& renderer,
                                               nxui::ThreadPool& threadPool)
    : m_gpu(gpu), m_renderer(renderer), m_threadPool(threadPool) {
    setRect({0.f, 0.f, 1280.f, 720.f});
    setVisible(false);
    setFocusable(true);
    setFrameworkTouchEnabled(false);

    auto addDirection = [this](nxui::Button button, int delta) {
        addAction(static_cast<std::uint64_t>(button),
                  [this, delta]() { moveSelection(delta); });
    };
    addDirection(nxui::Button::DUp, -1);
    addDirection(nxui::Button::LStickU, -1);
    addDirection(nxui::Button::DDown, 1);
    addDirection(nxui::Button::LStickD, 1);
    addDirection(nxui::Button::DLeft, -5);
    addDirection(nxui::Button::LStickL, -5);
    addDirection(nxui::Button::DRight, 5);
    addDirection(nxui::Button::LStickR, 5);
    addAction(static_cast<std::uint64_t>(nxui::Button::A),
              [this]() { activateSelection(); });
    addAction(static_cast<std::uint64_t>(nxui::Button::B),
              [this]() { hide(); });
}

void LocalImagePickerScreen::setCanvasSize(float width, float height) {
    m_canvasW = width > 1.f ? width : 1280.f;
    m_canvasH = height > 1.f ? height : 720.f;
    setRect({0.f, 0.f, m_canvasW, m_canvasH});
}

nxui::Rect LocalImagePickerScreen::panelRect() const {
    if (isPortraitCanvas()) {
        constexpr float kMarginX = 16.f;
        constexpr float kMarginY = 20.f;
        return {kMarginX, kMarginY,
                std::max(1.f, m_canvasW - kMarginX * 2.f),
                std::max(1.f, m_canvasH - kMarginY * 2.f)};
    }
    return {70.f, 38.f, 1140.f, 644.f};
}

float LocalImagePickerScreen::footerY() const {
    const nxui::Rect panel = panelRect();
    return panel.bottom() - (isPortraitCanvas() ? 40.f : 32.f);
}

nxui::Rect LocalImagePickerScreen::listRect() const {
    const nxui::Rect panel = panelRect();
    const float top = panel.y + 116.f;
    if (isPortraitCanvas()) {
        return {panel.x + 26.f, top, panel.width - 52.f, 560.f};
    }
    const float bottom = footerY() - 8.f;
    return {panel.x + 32.f, top, panel.width * 0.54f,
            std::max(1.f, bottom - top)};
}

nxui::Rect LocalImagePickerScreen::previewRect() const {
    const nxui::Rect panel = panelRect();
    if (isPortraitCanvas()) {
        return {panel.x + (panel.width - 320.f) * 0.5f,
                panel.y + 696.f, 320.f, 320.f};
    }
    const nxui::Rect list = listRect();
    const float x = list.right() + 22.f;
    const float availW = panel.right() - 32.f - x;
    const float side = std::max(64.f, std::min(availW, list.height - 56.f));
    return {x + (availW - side) * 0.5f, list.y, side, side};
}

int LocalImagePickerScreen::visibleRowCount() const {
    const nxui::Rect list = listRect();
    const float pitch = kRowHeight + kRowGap;
    return std::max(1, std::min(12, static_cast<int>((list.height + kRowGap) / pitch)));
}

std::string LocalImagePickerScreen::parentDirectory(const std::string& directory) {
    std::string dir = trimTrailingSlash(directory);
    if (dir == kSdRoot || (dir.size() <= 5 && dir.rfind("sdmc:", 0) == 0))
        return kSdRoot;
    const std::size_t slash = dir.find_last_of("/\\");
    if (slash == std::string::npos)
        return kSdRoot;
    if (slash == 5 && dir.rfind("sdmc:", 0) == 0)
        return kSdRoot;
    return dir.substr(0, slash);
}

void LocalImagePickerScreen::scanCurrentDirectory() {
    m_entries.clear();
    if (m_currentDir.empty())
        m_currentDir = kDefaultIconDir;
    if (trimTrailingSlash(m_currentDir) != kSdRoot) {
        Entry parent;
        parent.kind = EntryKind::Parent;
        parent.name = "..";
        parent.path = parentDirectory(m_currentDir);
        m_entries.push_back(std::move(parent));
    }

    std::vector<Entry> folders;
    std::vector<Entry> images;
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::path(m_currentDir);
    std::filesystem::directory_iterator it(dir, ec);
    for (const auto end = std::filesystem::directory_iterator();
         !ec && it != end; it.increment(ec)) {
        if (folders.size() + images.size() >= kMaxDirectoryEntries)
            break;
        std::error_code entryEc;
        const auto& path = it->path();
        const std::string name = path.filename().string();
        if (name.empty() || name[0] == '.')
            continue;
        if (it->is_directory(entryEc)) {
            Entry entry;
            entry.kind = EntryKind::Folder;
            entry.name = name;
            entry.path = path.string();
            folders.push_back(std::move(entry));
            continue;
        }
        entryEc.clear();
        if (!it->is_regular_file(entryEc) || !supportedImage(path.string()))
            continue;
        Entry entry;
        entry.kind = EntryKind::Image;
        entry.name = name;
        entry.path = path.string();
        images.push_back(std::move(entry));
    }

    auto byName = [](const Entry& a, const Entry& b) {
        return lowerName(a.name) < lowerName(b.name);
    };
    std::sort(folders.begin(), folders.end(), byName);
    std::sort(images.begin(), images.end(), byName);
    for (auto& folder : folders)
        m_entries.push_back(std::move(folder));
    for (auto& image : images)
        m_entries.push_back(std::move(image));
}

void LocalImagePickerScreen::enterDirectory(const std::string& path) {
    const std::string previous = m_currentDir;
    cancelPreview();
    m_currentDir = trimTrailingSlash(path.empty() ? std::string(kSdRoot) : path);
    scanCurrentDirectory();
    m_selected = 0;
    if (!previous.empty()) {
        for (std::size_t i = 0; i < m_entries.size(); ++i) {
            if (m_entries[i].kind == EntryKind::Folder
                && trimTrailingSlash(m_entries[i].path) == previous) {
                m_selected = static_cast<int>(i);
                break;
            }
        }
    }
    if (m_selected == 0 && m_entries.size() > 1)
        m_selected = 1;
    m_visibleStart = 0;
    schedulePreview();
}

void LocalImagePickerScreen::show(std::uint64_t titleId, const std::string& title) {
    cancelPreview();
    m_titleId = titleId;
    m_title = title;
    m_currentDir = kDefaultIconDir;
    std::error_code ec;
    std::filesystem::create_directories(m_currentDir, ec);
    scanCurrentDirectory();
    m_selected = m_entries.size() > 1 ? 1 : 0;
    m_visibleStart = 0;
    m_active = true;
    setVisible(true);
    schedulePreview();
}

void LocalImagePickerScreen::hide() {
    if (!m_active)
        return;
    m_active = false;
    cancelPreview();
    m_entries.clear();
    m_currentDir.clear();
    setVisible(false);
    if (m_closedCb)
        m_closedCb();
}

void LocalImagePickerScreen::wait() {
    cancelPreview();
    for (auto& future : m_retired) {
        if (future.valid())
            future.wait();
    }
    m_retired.clear();
}

void LocalImagePickerScreen::cancelPreview() {
    if (m_state)
        m_state->cancelled.store(true);
    if (m_future.valid())
        m_retired.push_back(std::move(m_future));
    m_state.reset();
    m_future = std::future<void>{};
    m_texture = nxui::Texture{};
    m_loading = false;
    m_failed = false;
    m_previewError.clear();
}

LocalImagePickerScreen::PreviewImage LocalImagePickerScreen::decodePreview(
    const std::string& path, std::string* error) {
    PreviewImage out;
    switchu::local_icons::Image image;
    if (!switchu::local_icons::decode(path, kPreviewMaxSide, image, error))
        return out;
    out.width = image.width;
    out.height = image.height;
    out.rgba = std::move(image.rgba);
    return out;
}

void LocalImagePickerScreen::schedulePreview() {
    cancelPreview();
    if (m_selected < 0 || m_selected >= static_cast<int>(m_entries.size()))
        return;
    const Entry& entry = m_entries[static_cast<std::size_t>(m_selected)];
    if (entry.kind != EntryKind::Image)
        return;
    m_loading = true;
    m_failed = false;
    m_state = std::make_shared<DecodeState>();
    auto state = m_state;
    const std::string path = entry.path;
    m_future = m_threadPool.submit([state, path]() {
        if (state->cancelled.load())
            return;
        std::string error;
        PreviewImage image = decodePreview(path, &error);
        if (!state->cancelled.load()) {
            state->image = std::move(image);
            state->error = std::move(error);
        }
    });
}

void LocalImagePickerScreen::moveSelection(int delta) {
    const int count = static_cast<int>(m_entries.size());
    if (count <= 0 || delta == 0)
        return;
    const int next = ((m_selected + delta) % count + count) % count;
    if (next == m_selected)
        return;
    m_selected = next;
    schedulePreview();
}

void LocalImagePickerScreen::activateSelection() {
    if (m_selected < 0 || m_selected >= static_cast<int>(m_entries.size()))
        return;
    const Entry entry = m_entries[static_cast<std::size_t>(m_selected)];
    if (entry.kind == EntryKind::Parent || entry.kind == EntryKind::Folder) {
        enterDirectory(entry.path);
        return;
    }
    // Wait for the bounded decode so a corrupt or oversized file can never be
    // applied while the preview is still loading.
    if (m_loading || m_failed)
        return;
    if (m_applyCb)
        m_applyCb(m_titleId, entry.path);
    hide();
}

void LocalImagePickerScreen::handleTouch(nxui::Input& input) {
    if (!m_active || !input.touchUp())
        return;
    for (int i = 0; i < m_rowRectCount; ++i) {
        if (!m_rowRects[static_cast<std::size_t>(i)].contains(
                input.touchX(), input.touchY()))
            continue;
        const int index = m_visibleStart + i;
        if (index < 0 || index >= static_cast<int>(m_entries.size()))
            return;
        if (m_selected == index) {
            activateSelection();
        } else {
            m_selected = index;
            schedulePreview();
        }
        return;
    }
}

void LocalImagePickerScreen::onUpdate(float) {
    if (!m_active)
        return;

    for (std::size_t i = 0; i < m_retired.size();) {
        if (!m_retired[i].valid()
            || m_retired[i].wait_for(std::chrono::seconds(0))
                   != std::future_status::ready) {
            ++i;
            continue;
        }
        try { m_retired[i].get(); } catch (...) {}
        m_retired.erase(m_retired.begin() + static_cast<std::ptrdiff_t>(i));
    }

    if (!m_future.valid()
        || m_future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;

    try { m_future.get(); } catch (...) {}
    m_future = std::future<void>{};
    auto state = m_state;
    m_state.reset();
    m_loading = false;
    if (!state || state->cancelled.load())
        return;
    m_previewError = state->error;

    auto& image = state->image;
    if (!image.rgba.empty()) {
        m_texture = nxui::Texture{};
        if (!m_texture.loadFromPixels(m_gpu, m_renderer, image.rgba.data(),
                                      image.width, image.height))
            m_failed = true;
        image.rgba.clear();
    }
    if (!m_texture.valid())
        m_failed = true;
}

void LocalImagePickerScreen::onRender(nxui::Renderer& renderer) {
    if (!m_active || !m_theme)
        return;

    renderer.drawRect(rect(), nxui::Color(0.f, 0.f, 0.f, 0.62f));
    const nxui::Rect panel = panelRect();
    switchu::ui::chrome::drawPanelShadow(renderer, panel,
                                         switchu::ui::chrome::kRadiusPanel, 1.f);
    renderer.drawRoundedRect(panel,
                             m_theme->panelBase.withAlpha(switchu::ui::chrome::kModalAlpha),
                             switchu::ui::chrome::kRadiusPanel);
    renderer.drawRoundedRectOutline(
        panel, m_theme->panelBorder.withAlpha(switchu::ui::chrome::kModalRim),
        switchu::ui::chrome::kRadiusPanel, 1.5f);

    nxui::Font* titleFont = m_font ? m_font : m_smallFont;
    nxui::Font* bodyFont = m_smallFont ? m_smallFont : m_font;
    const float padX = isPortraitCanvas() ? 26.f : 32.f;
    const float textX = panel.x + padX;
    const float textWidth = std::max(1.f, panel.width - padX * 2.f);
    const float titleY = panel.y + 20.f;
    const float gameY = panel.y + 56.f;
    const float pathY = panel.y + 84.f;

    if (titleFont) {
        renderer.drawText("Choose image file", {textX, titleY}, titleFont,
                          m_theme->textPrimary,
                          isPortraitCanvas() ? 0.92f : 1.f);
        const std::string gameLine = m_title.empty()
            ? std::string("Game icon")
            : ("Game: " + m_title);
        renderer.drawText(
            ellipsize(titleFont, gameLine, textWidth, 0.80f),
            {textX, gameY}, titleFont, m_theme->textSecondary, 0.80f);
    }
    if (bodyFont) {
        renderer.drawText(
            ellipsize(bodyFont, m_currentDir, textWidth, 0.82f),
            {textX, pathY}, bodyFont, m_theme->textSecondary, 0.82f);
    }

    const nxui::Rect list = listRect();
    const int rows = visibleRowCount();
    const int count = static_cast<int>(m_entries.size());
    if (m_selected < m_visibleStart)
        m_visibleStart = m_selected;
    if (m_selected >= m_visibleStart + rows)
        m_visibleStart = m_selected - rows + 1;
    m_visibleStart = std::clamp(m_visibleStart, 0, std::max(0, count - rows));
    m_rowRectCount = 0;

    const nxui::Rect clip{list.x, list.y, list.width, list.height};
    renderer.pushClipRect(clip);
    for (int local = 0; local < rows; ++local) {
        const int index = m_visibleStart + local;
        const nxui::Rect row{list.x, list.y + local * (kRowHeight + kRowGap),
                             list.width, kRowHeight};
        if (local < static_cast<int>(m_rowRects.size())) {
            m_rowRects[static_cast<std::size_t>(local)] = row;
            if (index < count)
                m_rowRectCount = local + 1;
        }
        if (index >= count)
            continue;
        const Entry& entry = m_entries[static_cast<std::size_t>(index)];
        const bool focused = index == m_selected;
        renderer.drawRoundedRect(row,
            m_theme->panelBorder.withAlpha(focused ? 0.34f : 0.18f), 14.f);
        if (focused) {
            renderer.drawRoundedRectOutline(row.expanded(3.f),
                                            m_theme->cursorNormal, 16.f, 3.5f);
        }
        if (!bodyFont)
            continue;
        std::string label = entry.kind == EntryKind::Parent
            ? std::string("..  Up one folder")
            : entry.kind == EntryKind::Folder
                ? entry.name + "/"
                : entry.name;
        label = ellipsize(bodyFont, label, row.width - 42.f, 0.98f);
        renderer.drawText(label, {row.x + 21.f, row.y + 13.f}, bodyFont,
                          entry.kind == EntryKind::Parent
                              ? m_theme->textSecondary
                              : m_theme->textPrimary,
                          0.98f);
    }
    renderer.popClipRect();

    if (count <= 1 && bodyFont) {
        const std::string emptyText = "No image files in this folder.";
        const float w = bodyFont->measure(emptyText).x * 0.95f;
        renderer.drawText(emptyText,
                          {list.x + (list.width - w) * 0.5f,
                           list.y + 84.f},
                          bodyFont, m_theme->textSecondary, 0.95f);
    }

    const Entry* selected = (m_selected >= 0 && m_selected < count)
        ? &m_entries[static_cast<std::size_t>(m_selected)]
        : nullptr;
    const nxui::Rect preview = previewRect();
    renderer.drawRoundedRect(preview, m_theme->panelBorder.withAlpha(0.20f), 18.f);
    auto drawCenteredPreview = [&](const std::string& text, float y,
                                   nxui::Font* font, const nxui::Color& color,
                                   float scale) {
        if (!font)
            return;
        const float w = font->measure(text).x * scale;
        renderer.drawText(text, {preview.x + (preview.width - w) * 0.5f, y},
                          font, color, scale);
    };
    if (selected && selected->kind == EntryKind::Image) {
        if (m_loading) {
            drawCenteredPreview("Loading preview...",
                                preview.y + preview.height * 0.5f - 14.f,
                                titleFont, m_theme->textSecondary, 0.88f);
        } else if (m_failed || !m_texture.valid()) {
            drawCenteredPreview("Cannot use this image",
                                preview.y + preview.height * 0.5f - 30.f,
                                titleFont, m_theme->textPrimary, 0.88f);
            const std::string reason = m_previewError.empty()
                ? std::string("Use PNG, JPEG, BMP or GIF.")
                : ellipsize(bodyFont, m_previewError,
                            preview.width - 24.f, 0.78f);
            drawCenteredPreview(reason,
                                preview.y + preview.height * 0.5f + 12.f,
                                bodyFont, m_theme->textSecondary, 0.78f);
        } else {
            renderer.drawTexture(&m_texture,
                                 containRect(static_cast<float>(m_texture.width()),
                                             static_cast<float>(m_texture.height()),
                                             preview.shrunk(8.f)),
                                 nxui::Color::white());
        }
    } else if (selected && selected->kind == EntryKind::Folder) {
        drawCenteredPreview("Folder",
                            preview.y + preview.height * 0.5f - 28.f,
                            titleFont, m_theme->textPrimary, 0.92f);
        drawCenteredPreview("Press A to open",
                            preview.y + preview.height * 0.5f + 8.f,
                            bodyFont, m_theme->textSecondary, 0.90f);
    } else if (selected && selected->kind == EntryKind::Parent) {
        drawCenteredPreview("Up one folder",
                            preview.y + preview.height * 0.5f - 14.f,
                            titleFont, m_theme->textSecondary, 0.88f);
    }
    renderer.drawRoundedRectOutline(preview,
                                    m_theme->panelBorder.withAlpha(0.48f), 18.f, 1.5f);

    const float infoWidth = isPortraitCanvas()
        ? textWidth
        : std::max(1.f, panel.right() - padX - preview.x);
    const float infoX = isPortraitCanvas() ? textX : preview.x;
    const float nameY = preview.bottom() + 14.f;
    if (titleFont && selected) {
        const std::string name = ellipsize(titleFont, selected->name,
                                           infoWidth, 0.82f);
        const float w = titleFont->measure(name).x * 0.82f;
        renderer.drawText(name, {infoX + (infoWidth - w) * 0.5f, nameY},
                          titleFont, m_theme->textPrimary, 0.82f);
    }
    if (bodyFont && selected) {
        const char* action = selected->kind == EntryKind::Image
            ? "A  Use this image"
            : "A  Open folder";
        const std::string actionText = selected->kind == EntryKind::Image && m_failed
            ? "Image cannot be used"
            : action;
        const float w = bodyFont->measure(actionText).x * 0.88f;
        renderer.drawText(actionText,
                          {infoX + (infoWidth - w) * 0.5f, nameY + 34.f},
                          bodyFont, m_theme->textSecondary, 0.88f);
    }

    if (bodyFont) {
        const std::string hints = "A  Open / Use     D-pad  Navigate     B  Close";
        renderer.drawText(hints, {textX, footerY()}, bodyFont,
                          m_theme->textSecondary,
                          isPortraitCanvas() ? 0.78f : 0.90f);
    }
}
