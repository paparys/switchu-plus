#pragma once

#include <nxui/Theme.hpp>
#include <nxui/core/Font.hpp>
#include <nxui/core/Input.hpp>
#include <nxui/core/Texture.hpp>
#include <nxui/core/ThreadPool.hpp>
#include <nxui/widgets/GlassWidget.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

/// Local SD-card image picker for per-game icon images. It lists folders and
/// supported image files, decodes a preview on a worker thread and returns the
/// chosen file path. It starts in sdmc:/config/SwitchU/game_icons and the ".."
/// row lets the user browse any other SD folder.
class LocalImagePickerScreen final : public nxui::GlassWidget {
public:
    LocalImagePickerScreen(nxui::GpuDevice& gpu, nxui::Renderer& renderer,
                           nxui::ThreadPool& threadPool);

    void setFont(nxui::Font* font) { m_font = font; }
    void setSmallFont(nxui::Font* font) { m_smallFont = font; }
    void setTheme(const nxui::Theme* theme) { m_theme = theme; }
    void setCanvasSize(float width, float height);

    void show(std::uint64_t titleId, const std::string& title);
    void hide();
    void wait();
    bool isActive() const { return m_active; }

    void onApply(std::function<void(std::uint64_t, const std::string&)> cb) {
        m_applyCb = std::move(cb);
    }
    void onClosed(std::function<void()> cb) { m_closedCb = std::move(cb); }
    void handleTouch(nxui::Input& input);

protected:
    void onUpdate(float dt) override;
    void onRender(nxui::Renderer& renderer) override;

private:
    enum class EntryKind {
        Parent,
        Folder,
        Image,
    };
    struct Entry {
        EntryKind kind = EntryKind::Folder;
        std::string name;
        std::string path;
    };
    struct PreviewImage {
        std::vector<std::uint8_t> rgba;
        int width = 0;
        int height = 0;
    };
    struct DecodeState {
        PreviewImage image;
        std::string error;
        std::atomic<bool> cancelled{false};
    };

    static PreviewImage decodePreview(const std::string& path, std::string* error);
    static std::string parentDirectory(const std::string& directory);

    void scanCurrentDirectory();
    void enterDirectory(const std::string& path);
    void moveSelection(int delta);
    void activateSelection();
    void cancelPreview();
    void schedulePreview();

    bool isPortraitCanvas() const { return m_canvasH > m_canvasW + 0.5f; }
    nxui::Rect panelRect() const;
    nxui::Rect listRect() const;
    nxui::Rect previewRect() const;
    float footerY() const;
    int visibleRowCount() const;

    nxui::GpuDevice& m_gpu;
    nxui::Renderer& m_renderer;
    nxui::ThreadPool& m_threadPool;
    nxui::Font* m_font = nullptr;
    nxui::Font* m_smallFont = nullptr;
    const nxui::Theme* m_theme = nullptr;

    std::uint64_t m_titleId = 0;
    std::string m_title;
    std::string m_currentDir;
    std::vector<Entry> m_entries;
    int m_selected = 0;
    int m_visibleStart = 0;
    std::array<nxui::Rect, 12> m_rowRects{};
    int m_rowRectCount = 0;

    nxui::Texture m_texture;
    std::shared_ptr<DecodeState> m_state;
    std::future<void> m_future;
    std::vector<std::future<void>> m_retired;
    bool m_active = false;
    bool m_loading = false;
    bool m_failed = false;
    std::string m_previewError;

    std::function<void(std::uint64_t, const std::string&)> m_applyCb;
    std::function<void()> m_closedCb;

    float m_canvasW = 1280.f;
    float m_canvasH = 720.f;
};
