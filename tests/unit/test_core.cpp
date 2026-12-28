#include "core/pdf_page_locator.hpp"
#include "core/canvas_state.hpp"
#include "core/config_manager.hpp"
#include "core/document_title_parser.hpp"
#include "core/eraser.hpp"
#include "core/ink_layer_plan.hpp"
#include "core/path_sanitizer.hpp"
#include "core/plugin_origin.hpp"
#include "core/presence_tracker.hpp"
#include "core/presentation_session.hpp"
#include "core/presentation_host.hpp"
#include "core/presentation_viewport.hpp"
#include "core/document_fingerprint.hpp"
#include "core/slide_identity_reconciler.hpp"
#include "core/slide_sequence_cache.hpp"
#include "core/timer_engine.hpp"
#include "core/types.hpp"
#include "core/utf8_paths.hpp"
#include "core/visual_page_matcher.hpp"
#include "ui/toolbar_layout.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <sys/stat.h>

#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace mint_ink {
namespace {

class TempDir {
public:
    TempDir() {
        const auto base = std::filesystem::temp_directory_path();
        path_ = base / ("mint_ink_test_" + std::to_string(::getpid()) + "_" + std::to_string(seq_++));
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
    static inline int seq_ = 0;
};

TEST(PresentationHostTest, IdentifiesSupportedEditorsFromWindowMetadata) {
    EXPECT_EQ(identify_presentation_host("DeckCraft - Slides", "ai.storyteller.deckcraft"),
              FocusedApp::DECKCRAFT);
    EXPECT_EQ(identify_presentation_host("Document - ONLYOFFICE", "desktopeditors"),
              FocusedApp::ONLYOFFICE);
    EXPECT_EQ(identify_presentation_host("Presentation1 - LibreOffice Impress", "soffice"),
              FocusedApp::LIBREOFFICE_IMPRESS);
    EXPECT_EQ(identify_presentation_host("Quarterly - PowerPoint", "PPTFrameClass"),
              FocusedApp::POWERPOINT);
    EXPECT_EQ(identify_presentation_host("Browser", "chrome"),
              FocusedApp::OTHER);
}

TEST(PresentationHostTest, MatchingIsCaseInsensitiveAndRequiresKnownHostTokens) {
    EXPECT_EQ(identify_presentation_host("deckCRAFT", ""),
              FocusedApp::DECKCRAFT);
    EXPECT_EQ(identify_presentation_host("Untitled", "LIBREOFFICE-IMPRESS"),
              FocusedApp::LIBREOFFICE_IMPRESS);
    EXPECT_FALSE(is_known_presentation_host("Document", "firefox"));
}

TEST(PresentationHostTest, FocusedAppClassificationAlsoRecognizesWordCraft) {
    EXPECT_EQ(identify_focused_app("WordCraft - Documento", "ai.storyteller.wordcraft"),
              FocusedApp::WORDCRAFT);
    EXPECT_EQ(identify_focused_app("DeckCraft - Slides", "ai.storyteller.deckcraft"),
              FocusedApp::DECKCRAFT);
    EXPECT_EQ(identify_focused_app("Browser", "chrome"), FocusedApp::OTHER);
}

TEST(DocumentFingerprintTest, DetectsFirstObservationAndUnchangedFile) {
    DocumentFingerprint fingerprint;
    const auto modified = std::filesystem::file_time_type{} + std::chrono::seconds(1);

    EXPECT_TRUE(fingerprint.observe("/tmp/deck.pptx", 1024, modified));
    EXPECT_FALSE(fingerprint.observe("/tmp/deck.pptx", 1024, modified));
}

TEST(DocumentFingerprintTest, DetectsPathSizeAndModificationTimeChanges) {
    DocumentFingerprint fingerprint;
    const auto modified = std::filesystem::file_time_type{} + std::chrono::seconds(1);
    const auto later = modified + std::chrono::seconds(1);

    EXPECT_TRUE(fingerprint.observe("/tmp/first.pptx", 1024, modified));
    EXPECT_TRUE(fingerprint.observe("/tmp/second.pptx", 1024, modified));
    EXPECT_TRUE(fingerprint.observe("/tmp/second.pptx", 2048, modified));
    EXPECT_TRUE(fingerprint.observe("/tmp/second.pptx", 2048, later));
    EXPECT_FALSE(fingerprint.observe("/tmp/second.pptx", 2048, later));
}

TEST(PresentationViewportTest, ClipsWindowGeometryToMonitorCoordinates) {
    const auto viewport = make_presentation_viewport(
        250, 140, 900, 700, 100, 40, 1000, 800);
    EXPECT_EQ(viewport.x, 150);
    EXPECT_EQ(viewport.y, 100);
    EXPECT_EQ(viewport.width, 850);
    EXPECT_EQ(viewport.height, 700);
}

TEST(PresentationViewportTest, UsesFullMonitorWhenWindowSizeIsUnavailable) {
    const auto viewport = make_presentation_viewport(
        0, 0, 0, 0, 200, 100, 1200, 900);
    EXPECT_EQ(viewport.x, 0);
    EXPECT_EQ(viewport.y, 0);
    EXPECT_EQ(viewport.width, 1200);
    EXPECT_EQ(viewport.height, 900);
}

TEST(ConfigManagerTest, CreatesDefaultConfigWith0600Permissions) {
    TempDir tmp;
    const auto cfg_path = tmp.path() / "mint-ink-toolbar" / "config.json";
    ConfigManager mgr(cfg_path);

    const auto res = mgr.load();
    EXPECT_FALSE(res.recovered_from_corruption);
    EXPECT_TRUE(std::filesystem::exists(cfg_path));
    
    #ifndef _WIN32
        struct stat st{};
        ASSERT_EQ(::stat(cfg_path.c_str(), &st), 0);
        EXPECT_EQ(st.st_mode & 0777, 0600);
    #endif
}

TEST(ConfigManagerTest, RecoversFromCorruptedJsonAndCreatesBackup) {
    TempDir tmp;
    const auto cfg_path = tmp.path() / "config.json";
    {
        std::ofstream out(cfg_path);
        out << "{ invalid json !!!";
    }

    ConfigManager mgr(cfg_path);
    const auto res = mgr.load();
    EXPECT_TRUE(res.recovered_from_corruption);

    auto bak_path = cfg_path;
    bak_path += ".bak";
    EXPECT_TRUE(std::filesystem::exists(bak_path));

    // Subsequent load should succeed cleanly.
    const auto res2 = mgr.load();
    EXPECT_FALSE(res2.recovered_from_corruption);
}

TEST(ConfigManagerTest, MigratesLegacyExportDirectoryToAutomatic) {
    TempDir tmp;
    const auto cfg_path = tmp.path() / "config.json";
    {
        std::ofstream out(cfg_path);
        out << R"({"ui":{"export_directory":"~/Pictures/Annotations"}})";
    }

    ConfigManager mgr(cfg_path);
    const auto res = mgr.load();
    EXPECT_TRUE(res.config.ui.export_directory.empty());
}

TEST(PathSanitizerTest, BlocksPathTraversalAndPathsOutsideHome) {
    TempDir tmp;
    const auto home = tmp.path() / "home_user";
    std::filesystem::create_directories(home / "Pictures");

    const auto bad1 = sanitize_export_path("/etc/cron.d/malicious.png", home, "~/Pictures/Annotations");
    EXPECT_FALSE(bad1.ok);

    const auto bad2 = sanitize_export_path("~/Pictures/../../etc/passwd", home, "~/Pictures/Annotations");
    EXPECT_FALSE(bad2.ok);

    const auto good = sanitize_export_path("", home, "~/Pictures/Annotations", "snap.png");
    EXPECT_TRUE(good.ok);
    EXPECT_EQ(good.resolved_path, std::filesystem::canonical(home) / "Pictures" / "Annotations" / "snap.png");
}

TEST(PathSanitizerTest, AllowsLocalizedPicturesDirectoryOutsideHome) {
    TempDir tmp;
    const auto home = tmp.path() / "home_user";
    const auto pictures = tmp.path() / "Imágenes";
    std::filesystem::create_directories(home);
    std::filesystem::create_directories(pictures);

    const auto good = sanitize_export_path(
        {}, home, pictures / "Mint Ink Toolbar", "snap.png", pictures);
    EXPECT_TRUE(good.ok);
    EXPECT_EQ(good.resolved_path,
              std::filesystem::canonical(pictures) / "Mint Ink Toolbar" / "snap.png");

    const auto bad = sanitize_export_path(
        tmp.path() / "otra" / "snap.png", home, pictures / "Mint Ink Toolbar", "snap.png", pictures);
    EXPECT_FALSE(bad.ok);
}

TEST(PathSanitizerTest, AcceptsLocalizedFolderNamesInsideHome) {
    TempDir tmp;
    const auto home = tmp.path() / "home_user";
    const auto pictures = home / "Imágenes";
    std::filesystem::create_directories(pictures);

    const auto res = sanitize_export_path(
        {}, home, pictures / "Mint Ink Toolbar", "captura.png", pictures);
    EXPECT_TRUE(res.ok);
    EXPECT_EQ(res.resolved_path,
              std::filesystem::canonical(home) / "Imágenes" / "Mint Ink Toolbar" / "captura.png");
}

TEST(Utf8PathTest, RoundTripsLocalizedNames) {
    const auto path = path_from_utf8("/tmp/Imágenes/año.png");
    EXPECT_EQ(path_to_utf8(path), "/tmp/Imágenes/año.png");
}

TEST(CanvasStateTest, EnforcesStrokeAndPointLimitsAndUndoRedo) {
    CanvasState state;
    state.set_tool(ToolType::PEN);
    ASSERT_TRUE(state.set_color("#FF0000"));
    EXPECT_FALSE(state.set_color("not-a-color"));

    // Test max points per stroke (10,000)
    ASSERT_TRUE(state.begin_stroke(10.0, 10.0, 0.8, 100));
    for (int i = 1; i < 10050; ++i) {
        state.append_stroke_point(10.0 + i * 0.1, 10.0, 0.8, 100 + i);
    }
    state.end_stroke();
    ASSERT_EQ(state.strokes().size(), 1U);
    EXPECT_LE(state.strokes()[0].points.size(), kMaxPointsPerStroke);

    // Test max undo strokes (200)
    for (int s = 0; s < 250; ++s) {
        state.begin_stroke(0.0, static_cast<double>(s), 1.0, 1000 + s);
        state.append_stroke_point(50.0, static_cast<double>(s), 1.0, 1001 + s);
        state.end_stroke();
    }
    EXPECT_EQ(state.strokes().size(), kMaxUndoStrokes);
    EXPECT_EQ(state.undo_depth(), kMaxUndoStrokes);
}

TEST(CanvasStateTest, LaserDoesNotPolluteUndoAndDecaysAfter450Ms) {
    CanvasState state;
    state.set_tool(ToolType::LASER);
    state.add_laser_point(100.0, 100.0, 1000);
    state.add_laser_point(120.0, 120.0, 1200);
    EXPECT_EQ(state.laser_points().size(), 2U);
    EXPECT_EQ(state.undo_depth(), 0U);

    state.prune_laser_points(1651);
    EXPECT_TRUE(state.laser_points().empty());
    EXPECT_EQ(state.undo_depth(), 0U);
}

TEST(CanvasStateTest, EraserRemovesHitStrokesAndSupportsUndoRedo) {
    CanvasState state;
    state.set_tool(ToolType::PEN);

    state.begin_stroke(100.0, 100.0, 1.0, 1);
    state.append_stroke_point(300.0, 100.0, 1.0, 2);
    state.end_stroke();

    state.begin_stroke(100.0, 500.0, 1.0, 3);
    state.append_stroke_point(300.0, 500.0, 1.0, 4);
    state.end_stroke();

    ASSERT_EQ(state.strokes().size(), 2U);

    state.set_tool(ToolType::ERASER_STROKE);
    // Miss (> 10 px away)
    EXPECT_EQ(state.erase_strokes_along_segment(200.0, 120.0, 200.0, 140.0), 0U);
    // Hit (< 10 px away from y=100)
    EXPECT_EQ(state.erase_strokes_along_segment(200.0, 95.0, 200.0, 105.0), 1U);
    EXPECT_EQ(state.strokes().size(), 1U);

    EXPECT_TRUE(state.undo());
    EXPECT_EQ(state.strokes().size(), 2U);

    EXPECT_TRUE(state.redo());
    EXPECT_EQ(state.strokes().size(), 1U);
}

TEST(CanvasStateTest, PassthroughClearsBackdropAndBlackboardExitsPassthrough) {
    CanvasState state;
    EXPECT_EQ(state.active_tool(), ToolType::PASSTHROUGH);
    EXPECT_FALSE(state.is_overlay_interactive());

    state.set_backdrop(BackdropMode::BLACK);
    EXPECT_EQ(state.backdrop_mode(), BackdropMode::BLACK);
    EXPECT_EQ(state.active_tool(), ToolType::PEN);
    EXPECT_TRUE(state.is_overlay_interactive());

    state.set_tool(ToolType::PASSTHROUGH);
    EXPECT_EQ(state.backdrop_mode(), BackdropMode::TRANSPARENT);
    EXPECT_FALSE(state.is_overlay_interactive());
}

TEST(TimerEngineTest, CountdownTransitionsWarningAndOvertime) {
    int64_t fake_now_ms = 10000;
    TimerConfig cfg{};
    cfg.default_mode = TimerMode::COUNTDOWN;
    cfg.default_countdown_sec = 100;
    cfg.warning_threshold_pct = 80;
    cfg.show_overtime = true;

    TimerEngine timer(cfg, [&fake_now_ms]() { return fake_now_ms; });
    EXPECT_FALSE(timer.configure(TimerMode::COUNTDOWN, 0));
    EXPECT_TRUE(timer.configure(TimerMode::COUNTDOWN, 100));

    ASSERT_TRUE(timer.start());
    EXPECT_EQ(timer.status(), TimerStatus::RUNNING);

    fake_now_ms += 80000;
    EXPECT_EQ(timer.tick(), TimerThresholdEvent::WARNING);
    EXPECT_EQ(timer.status(), TimerStatus::WARNING);

    // Subsequent ticks in WARNING should not re-emit WARNING
    fake_now_ms += 5000;
    EXPECT_EQ(timer.tick(), TimerThresholdEvent::NONE);

    // Total 105s -> +00:05 overtime
    fake_now_ms += 20000;
    EXPECT_EQ(timer.tick(), TimerThresholdEvent::EXPIRED);
    EXPECT_EQ(timer.status(), TimerStatus::EXPIRED_OVERTIME);
    EXPECT_EQ(timer.formatted_display(), "+00:05");
}

TEST(ToolbarLayoutTest, AdaptsToScreenDimensionsAndRotation) {
    struct ScreenCase {
        int w;
        int h;
        Orientation ori;
    };
    const ScreenCase cases[] = {
        {1920, 1080, Orientation::HORIZONTAL},
        {1920, 1080, Orientation::VERTICAL},
        {1366, 768, Orientation::HORIZONTAL},
        {1366, 768, Orientation::VERTICAL},
        {1280, 720, Orientation::VERTICAL},
        {768, 1024, Orientation::HORIZONTAL},
        {768, 1024, Orientation::VERTICAL},
        {640, 480, Orientation::HORIZONTAL},
        {640, 480, Orientation::VERTICAL},
        {3840, 2160, Orientation::HORIZONTAL},
        {3840, 2160, Orientation::VERTICAL},
    };

    for (const auto& c : cases) {
        const auto m = compute_toolbar_layout(c.w, c.h, c.ori, true, false);
        int est_main = 0;
        int est_cross = 0;
        detail::estimate_toolbar_size(m, c.ori, true, false, est_main, est_cross);

        const int est_w = (c.ori == Orientation::HORIZONTAL) ? est_main : est_cross;
        const int est_h = (c.ori == Orientation::HORIZONTAL) ? est_cross : est_main;
        EXPECT_LE(est_w, c.w) << "Overflow width for " << c.w << "x" << c.h;
        EXPECT_LE(est_h, c.h) << "Overflow height for " << c.w << "x" << c.h;
        EXPECT_GE(m.icon_px, 14);
        EXPECT_LE(m.icon_px, 36);
    }

    // On 1366x768, horizontal fits at default 28px while vertical scales down to fit 768px height.
    const auto h_1366 = compute_toolbar_layout(1366, 768, Orientation::HORIZONTAL, true, false);
    const auto v_1366 = compute_toolbar_layout(1366, 768, Orientation::VERTICAL, true, false);
    EXPECT_EQ(h_1366.icon_px, 28);
    EXPECT_EQ(h_1366.lanes, 1);
    EXPECT_LT(v_1366.icon_px, h_1366.icon_px);
    EXPECT_EQ(v_1366.lanes, 1);

    // On 640x480 vertical, toolbar wraps into multiple columns instead of overflowing.
    const auto v_640 = compute_toolbar_layout(640, 480, Orientation::VERTICAL, true, false);
    EXPECT_GT(v_640.lanes, 1);

    // On 4K, icons scale up moderately while staying within bounds.
    const auto uhd = compute_toolbar_layout(3840, 2160, Orientation::HORIZONTAL, true, false);
    EXPECT_GT(uhd.icon_px, 28);
}

TEST(ToolbarLayoutTest, PresentationButtonDoesNotOverflow) {
    struct ScreenCase {
        int w;
        int h;
        Orientation ori;
    };
    const ScreenCase cases[] = {
        {1920, 1080, Orientation::HORIZONTAL},
        {1920, 1080, Orientation::VERTICAL},
        {1366, 768, Orientation::HORIZONTAL},
        {1366, 768, Orientation::VERTICAL},
        {1280, 720, Orientation::VERTICAL},
        {768, 1024, Orientation::HORIZONTAL},
        {768, 1024, Orientation::VERTICAL},
        {640, 480, Orientation::HORIZONTAL},
        {640, 480, Orientation::VERTICAL},
        {3840, 2160, Orientation::HORIZONTAL},
        {3840, 2160, Orientation::VERTICAL},
    };

    for (const auto& c : cases) {
        const auto m = compute_toolbar_layout(c.w, c.h, c.ori, true, false, true);
        int est_main = 0;
        int est_cross = 0;
        detail::estimate_toolbar_size(m, c.ori, true, false, est_main, est_cross, true);

        const int est_w = (c.ori == Orientation::HORIZONTAL) ? est_main : est_cross;
        const int est_h = (c.ori == Orientation::HORIZONTAL) ? est_cross : est_main;
        EXPECT_LE(est_w, c.w) << "Overflow width for " << c.w << "x" << c.h;
        EXPECT_LE(est_h, c.h) << "Overflow height for " << c.w << "x" << c.h;
        EXPECT_GE(m.icon_px, 14);
        EXPECT_LE(m.icon_px, 36);
    }
}

TEST(FocusedAppTest, OnlyPresentationAppsSupportPresentationMode) {
    EXPECT_TRUE(supports_presentation_mode(FocusedApp::DECKCRAFT));
    EXPECT_TRUE(supports_presentation_mode(FocusedApp::POWERPOINT));
    EXPECT_TRUE(supports_presentation_mode(FocusedApp::ONLYOFFICE));
    EXPECT_TRUE(supports_presentation_mode(FocusedApp::LIBREOFFICE_IMPRESS));
    EXPECT_FALSE(supports_presentation_mode(FocusedApp::WORDCRAFT));
    EXPECT_FALSE(supports_presentation_mode(FocusedApp::OTHER));

    EXPECT_STREQ(presentation_start_shortcut(FocusedApp::ONLYOFFICE, false), "Control+F5");
    EXPECT_STREQ(presentation_start_shortcut(FocusedApp::ONLYOFFICE, true), "Control+F5");
    EXPECT_STREQ(presentation_start_shortcut(FocusedApp::POWERPOINT, false), "F5");
    EXPECT_STREQ(presentation_start_shortcut(FocusedApp::POWERPOINT, true), "Shift+F5");
    EXPECT_STREQ(presentation_start_shortcut(FocusedApp::LIBREOFFICE_IMPRESS, false), "F5");
    EXPECT_STREQ(presentation_start_shortcut(FocusedApp::LIBREOFFICE_IMPRESS, true), "Shift+F5");
    EXPECT_STREQ(presentation_start_shortcut(FocusedApp::DECKCRAFT, false), "F5");
    EXPECT_STREQ(presentation_start_shortcut(FocusedApp::DECKCRAFT, true), "Shift+F5");

    // OnlyOffice can only start from the first slide: the caller has to walk
    // up to the inserted slide with successive "next slide" key presses.
    EXPECT_EQ(presentation_navigation_steps(FocusedApp::ONLYOFFICE, 4), 3);
    EXPECT_EQ(presentation_navigation_steps(FocusedApp::ONLYOFFICE, 1), 0);
    EXPECT_EQ(presentation_navigation_steps(FocusedApp::ONLYOFFICE, 0), 0);
    EXPECT_EQ(presentation_navigation_steps(FocusedApp::POWERPOINT, 4), 0);
    EXPECT_EQ(presentation_navigation_steps(FocusedApp::LIBREOFFICE_IMPRESS, 4), 0);
    EXPECT_EQ(presentation_navigation_steps(FocusedApp::DECKCRAFT, 4), 0);
}

TEST(DocumentFormatTest, DetectsPptxAndMacroEnabledPptmPaths) {
    EXPECT_EQ(detect_format_from_path("C:/Presentaciones/demo.pptx"), DocumentFormat::PPTX);
    EXPECT_EQ(detect_format_from_path("C:/Presentaciones/demo.pptm"), DocumentFormat::PPTM);
    EXPECT_EQ(detect_format_from_path("C:/Presentaciones/demo.PPTM"), DocumentFormat::PPTM);
    EXPECT_EQ(detect_format_from_path("C:/Presentaciones/demo.pdf"), DocumentFormat::PDF);
}

TEST(DocumentTitleParserTest, ExtractsPptxAndPdfFromCommonTitles) {
    const auto onlyoffice = extract_document_candidate_from_title("Clase_01.pptx - ONLYOFFICE");
    ASSERT_TRUE(onlyoffice.has_value());
    EXPECT_EQ(onlyoffice->filename, "Clase_01.pptx");
    EXPECT_EQ(onlyoffice->format, DocumentFormat::PPTX);

    const auto powerpoint_macro = extract_document_candidate_from_title(
        "pptBC53.pptm [Autoguardado] - PowerPoint");
    ASSERT_TRUE(powerpoint_macro.has_value());
    EXPECT_EQ(powerpoint_macro->filename, "pptBC53.pptm");
    EXPECT_EQ(powerpoint_macro->format, DocumentFormat::PPTM);
    EXPECT_EQ(document_stem_from_title("pptBC53.pptm [Autoguardado] - PowerPoint"), "pptBC53");

    const auto powerpoint_copy = extract_document_candidate_from_title(
        "pptBC53.pptm [Autoguardado] - copia - PowerPoint");
    ASSERT_TRUE(powerpoint_copy.has_value());
    EXPECT_EQ(powerpoint_copy->filename, "pptBC53.pptm [Autoguardado] - copia.pptm");
    EXPECT_EQ(powerpoint_copy->format, DocumentFormat::PPTM);

    const auto okular = extract_document_candidate_from_title("Apuntes Finales.pdf \xE2\x80\x94 Okular");
    ASSERT_TRUE(okular.has_value());
    EXPECT_EQ(okular->filename, "Apuntes Finales.pdf");
    EXPECT_EQ(okular->format, DocumentFormat::PDF);

    const auto chrome = extract_document_candidate_from_title("*informe.pdf - Google Chrome");
    ASSERT_TRUE(chrome.has_value());
    EXPECT_EQ(chrome->filename, "informe.pdf");
    EXPECT_EQ(chrome->format, DocumentFormat::PDF);

    EXPECT_FALSE(extract_document_candidate_from_title("Terminal - bash").has_value());

    EXPECT_EQ(document_stem_from_title("Presentación1.pptx — ONLYOFFICE"), "Presentación1");
    EXPECT_EQ(document_stem_from_title("*mi.tema.pptx - PowerPoint"), "mi.tema");
    EXPECT_EQ(document_stem_from_title("Quarterly - PowerPoint"), "Quarterly");
    EXPECT_EQ(document_stem_from_title("Apuntes Finales.pdf — Okular"), "Apuntes Finales");
    EXPECT_EQ(document_stem_from_title("Clase 1 — Presentación"), "Clase 1");
}

TEST(SlideIdentityReconcilerTest, RejectsEmptyDuplicateAndBlankIds) {
    EXPECT_FALSE(SlideIdentityReconciler::is_valid_sequence({}));
    EXPECT_FALSE(SlideIdentityReconciler::is_valid_sequence({"slide-A", ""}));
    EXPECT_FALSE(SlideIdentityReconciler::is_valid_sequence({"slide-A", "slide-A"}));
    EXPECT_TRUE(SlideIdentityReconciler::is_valid_sequence({"slide-A", "slide-B"}));
}

TEST(SlideIdentityReconcilerTest, BootstrapsLegacyPagesOnlyFromInitialSnapshot) {
    PageAnnotations page1;
    page1.page_number = 1;
    page1.strokes.resize(1);
    PageAnnotations page2;
    page2.page_number = 2;
    page2.strokes.resize(2);
    const std::map<int, PageAnnotations> legacy{{1, page1}, {2, page2}};

    const auto initial = SlideIdentityReconciler::reconcile(
        legacy, {}, {"slide-A", "slide-B"});
    ASSERT_EQ(initial.size(), 2U);
    EXPECT_EQ(initial.at(1).slide_id, "slide-A");
    EXPECT_EQ(initial.at(2).slide_id, "slide-B");
    EXPECT_EQ(initial.at(1).strokes.size(), 1U);
    EXPECT_EQ(initial.at(2).strokes.size(), 2U);

    const auto reordered = SlideIdentityReconciler::reconcile(
        initial, {"slide-A", "slide-B"}, {"slide-B", "slide-A"});
    ASSERT_EQ(reordered.size(), 2U);
    EXPECT_EQ(reordered.at(1).slide_id, "slide-B");
    EXPECT_EQ(reordered.at(1).strokes.size(), 2U);
    EXPECT_EQ(reordered.at(2).slide_id, "slide-A");
    EXPECT_EQ(reordered.at(2).strokes.size(), 1U);
}

TEST(SlideIdentityReconcilerTest, DropsDeletedSlidesAndDoesNotTransferTheirInk) {
    PageAnnotations page_a;
    page_a.page_number = 1;
    page_a.slide_id = "slide-A";
    page_a.strokes.resize(1);
    PageAnnotations page_b;
    page_b.page_number = 2;
    page_b.slide_id = "slide-B";
    page_b.strokes.resize(2);
    PageAnnotations page_c;
    page_c.page_number = 3;
    page_c.slide_id = "slide-C";
    page_c.strokes.resize(3);
    const std::map<int, PageAnnotations> pages{
        {1, page_a}, {2, page_b}, {3, page_c}};

    const auto after_delete = SlideIdentityReconciler::reconcile(
        pages, {"slide-A", "slide-B", "slide-C"}, {"slide-A", "slide-C"});
    ASSERT_EQ(after_delete.size(), 2U);
    EXPECT_EQ(after_delete.at(1).strokes.size(), 1U);
    EXPECT_EQ(after_delete.at(2).slide_id, "slide-C");
    EXPECT_EQ(after_delete.at(2).strokes.size(), 3U);

    const auto invalid = SlideIdentityReconciler::reconcile(
        pages, {"slide-A", "slide-B", "slide-C"}, {"slide-A", "slide-A"});
    EXPECT_EQ(invalid.size(), pages.size());
    EXPECT_EQ(invalid.at(2).slide_id, "slide-B");
}

TEST(PresenceTrackerTest, ReportsOnlyConfirmedChanges) {
    PresenceTracker tracker(2);
    EXPECT_EQ(tracker.update(false), PresenceChange::NONE);  // estado inicial
    EXPECT_EQ(tracker.update(false), PresenceChange::NONE);
    EXPECT_EQ(tracker.update(true), PresenceChange::NONE);
    EXPECT_EQ(tracker.update(true), PresenceChange::APPEARED);

    EXPECT_EQ(tracker.update(false), PresenceChange::NONE);
    EXPECT_TRUE(tracker.disappearing());
    EXPECT_EQ(tracker.update(true), PresenceChange::NONE);  // parpadeo
    EXPECT_FALSE(tracker.disappearing());

    EXPECT_EQ(tracker.update(false), PresenceChange::NONE);
    EXPECT_EQ(tracker.update(false), PresenceChange::DISAPPEARED);
    EXPECT_EQ(tracker.update(false), PresenceChange::NONE);
}

TEST(PresenceTrackerTest, DoesNotReportWhatWasAlreadyThereAtStart) {
    PresenceTracker tracker(1);
    EXPECT_EQ(tracker.update(true), PresenceChange::NONE);
    EXPECT_EQ(tracker.update(false), PresenceChange::DISAPPEARED);
}

TEST(PresenceTrackerTest, BuildsOfficeLockPathNextToDocument) {
    EXPECT_EQ(office_lock_path("/tmp/demo.pptx"),
              std::filesystem::path("/tmp/.~lock.demo.pptx#"));
}

TEST(PresentationSessionTest, TracksInkPendingToBeSaved) {
    CanvasState canvas;
    PresentationSession session;
    canvas.set_tool(ToolType::PEN);
    auto draw = [&](double x) {
        ASSERT_TRUE(canvas.begin_stroke(x, x, 1.0, 10));
        ASSERT_TRUE(canvas.append_stroke_point(x + 50.0, x + 50.0, 1.0, 20));
        ASSERT_TRUE(canvas.end_stroke());
    };
    EXPECT_FALSE(session.has_unsaved_annotations(canvas));

    DetectedDocument doc;
    doc.file_path = "/tmp/pending.pptx";
    doc.format = DocumentFormat::PPTX;
    ASSERT_TRUE(session.set_document(doc, canvas, 800, 600, 0, 0, 800, 600));
    EXPECT_FALSE(session.has_unsaved_annotations(canvas));

    draw(10.0);
    EXPECT_TRUE(session.has_unsaved_annotations(canvas));
    session.mark_annotations_saved(canvas);
    EXPECT_FALSE(session.has_unsaved_annotations(canvas));

    // Cambiar de página no convierte en pendiente la tinta ya guardada.
    session.switch_page(2, canvas, 800, 600, 0, 0, 800, 600);
    EXPECT_FALSE(session.has_unsaved_annotations(canvas));
    draw(100.0);
    session.switch_page(1, canvas, 800, 600, 0, 0, 800, 600);
    EXPECT_TRUE(session.has_unsaved_annotations(canvas));

    session.mark_annotations_saved(canvas);
    ASSERT_TRUE(canvas.clear_canvas());
    EXPECT_FALSE(session.has_unsaved_annotations(canvas));
}

class InkLayerPlanTest : public ::testing::Test {
protected:
    void SetUp() override {
        canvas.set_tool(ToolType::PEN);
        DetectedDocument doc;
        doc.file_path = "/tmp/layers.pptx";
        doc.format = DocumentFormat::PPTX;
        ASSERT_TRUE(session.set_document(doc, canvas, 800, 600, 0, 0, 800, 600));
    }

    void select(int page, const std::vector<std::string>& ids) {
        session.switch_page_from_host(page, ids, canvas, 800, 600, 0, 0, 800, 600);
    }

    std::string draw(double x) {
        EXPECT_TRUE(canvas.begin_stroke(x, x, 1.0, 10));
        EXPECT_TRUE(canvas.append_stroke_point(x + 50.0, x + 50.0, 1.0, 20));
        EXPECT_TRUE(canvas.end_stroke());
        session.sync_current_page(canvas, 800, 600, 0, 0, 800, 600);
        return canvas.strokes().back().id;
    }

    CanvasState canvas;
    PresentationSession session;
    const SlideRect editing{100, 100, 400, 225};
    const SlideRect projected{0, 75, 800, 450};
};

TEST_F(InkLayerPlanTest, SeparatesSlidesAndViews) {
    select(1, {"a", "b"});
    const auto first = draw(110);
    const auto second = draw(200);
    const auto third = draw(130);
    select(2, {"a", "b"});
    const auto fourth = draw(150);

    const auto plan = plan_ink_layers(
        session, {{first, editing}, {second, projected}, {third, editing}}, editing);
    ASSERT_TRUE(plan.has_value());
    ASSERT_EQ(plan->size(), 3u);
    EXPECT_EQ((*plan)[0].slide_id, "a");
    EXPECT_EQ((*plan)[0].strokes.size(), 2u);
    EXPECT_TRUE((*plan)[1].slide_rect.same_as(projected));
    // Sin rectángulo registrado se usa el de la vista actual.
    EXPECT_EQ((*plan)[2].slide_id, "b");
    EXPECT_EQ(stroke_ids(*plan), (std::set<std::string>{first, second, third, fourth}));
}

TEST_F(InkLayerPlanTest, FollowsSlidesReorderedBeforeSaving) {
    select(2, {"a", "b"});
    draw(110);
    select(1, {"b", "a"});
    const auto plan = plan_ink_layers(session, {}, editing);
    ASSERT_TRUE(plan.has_value());
    ASSERT_EQ(plan->size(), 1u);
    EXPECT_EQ((*plan)[0].slide_id, "b");
    EXPECT_EQ((*plan)[0].page_number, 1);
}

TEST_F(InkLayerPlanTest, RefusesInkThatCannotBeLocated) {
    std::string error;
    draw(110);
    EXPECT_FALSE(plan_ink_layers(session, {}, editing, &error).has_value());  // sin ID
    EXPECT_FALSE(error.empty());
    select(1, {"a", "b"});
    EXPECT_FALSE(plan_ink_layers(session, {}, std::nullopt).has_value());  // sin posición
    EXPECT_FALSE(plan_ink_layers(session, {}, SlideRect{}).has_value());
}

TEST_F(InkLayerPlanTest, RemovesOnlyInsertedInk) {
    select(1, {"a", "b"});
    draw(110);
    select(2, {"a", "b"});
    draw(120);
    const auto plan = plan_ink_layers(session, {}, editing);
    ASSERT_TRUE(plan.has_value());
    const auto late = draw(300);  // dibujado mientras se guardaba

    session.remove_annotations(stroke_ids(*plan), canvas);
    ASSERT_EQ(canvas.strokes().size(), 1u);
    EXPECT_EQ(canvas.strokes().front().id, late);
    EXPECT_FALSE(canvas.redo());
    EXPECT_FALSE(canvas.undo());
    EXPECT_TRUE(session.has_unsaved_annotations(canvas));
    select(1, {"a", "b"});
    EXPECT_TRUE(canvas.strokes().empty());
    const auto next = plan_ink_layers(session, {}, editing);
    ASSERT_TRUE(next.has_value());
    EXPECT_EQ(stroke_ids(*next), std::set<std::string>{late});
}

TEST_F(InkLayerPlanTest, SkipsInkAlreadyWrittenToTheFile) {
    select(1, {"a", "b"});
    draw(110);
    session.mark_annotations_saved(canvas);
    const auto plan = plan_ink_layers(session, {}, editing);
    ASSERT_TRUE(plan.has_value());
    EXPECT_TRUE(plan->empty());
}

TEST(SlideRectTest, FitsProjectedSlideWithoutDistortion) {
    const auto wide = fit_slide_rect({0, 0, 1600, 1000}, 16.0 / 9.0);
    EXPECT_TRUE(wide.same_as({0, 50, 1600, 900}));
    const auto classic = fit_slide_rect({0, 0, 1600, 900}, 4.0 / 3.0);
    EXPECT_TRUE(classic.same_as({200, 0, 1200, 900}));
    EXPECT_FALSE(fit_slide_rect({0, 0, 1600, 900}, 0.0).valid());
}

TEST(PresentationSessionTest, KeepsUnsavedInkOfOtherDocumentsUntilReturning) {
    CanvasState canvas;
    PresentationSession session;
    canvas.set_tool(ToolType::PEN);
    auto draw = [&](double x) {
        ASSERT_TRUE(canvas.begin_stroke(x, x, 1.0, 10));
        ASSERT_TRUE(canvas.append_stroke_point(x + 50.0, x + 50.0, 1.0, 20));
        ASSERT_TRUE(canvas.end_stroke());
    };
    DetectedDocument first;
    first.file_path = "/tmp/first.pptx";
    first.format = DocumentFormat::PPTX;
    DetectedDocument second = first;
    second.file_path = "/tmp/second.pptx";

    ASSERT_TRUE(session.set_document(first, canvas, 800, 600, 10, 20, 640, 360));
    draw(10.0);
    ASSERT_TRUE(session.set_document(second, canvas, 800, 600, 0, 0, 800, 600));
    EXPECT_TRUE(canvas.strokes().empty());  // la tinta no pasa a otro documento
    ASSERT_EQ(session.pending_documents(), std::vector<std::string>{first.file_path});
    const auto parked = session.pending_session(first.file_path);
    ASSERT_NE(parked, nullptr);
    // Se conserva la geometría del documento al que pertenece.
    EXPECT_EQ(parked->pages().at(1).ref_x, 10);
    EXPECT_EQ(parked->pages().at(1).ref_w, 640);
    session.clear_document();
    EXPECT_EQ(session.pending_documents().size(), 1u);

    ASSERT_TRUE(session.set_document(first, canvas, 800, 600, 10, 20, 640, 360));
    EXPECT_EQ(canvas.strokes().size(), 1u);
    EXPECT_TRUE(session.has_unsaved_annotations(canvas));
    EXPECT_TRUE(session.pending_documents().empty());

    // Sin nada pendiente no se aparta ni se arrastra tinta.
    session.mark_annotations_saved(canvas);
    ASSERT_TRUE(session.set_document(second, canvas, 800, 600, 0, 0, 800, 600));
    EXPECT_TRUE(session.pending_documents().empty());
    EXPECT_TRUE(canvas.strokes().empty());
    EXPECT_FALSE(session.has_unsaved_annotations(canvas));
}

TEST(PresentationSessionTest, StoresPerPageStrokesAndGeneratesAnnotatedPath) {
    CanvasState canvas;
    PresentationSession session;

    DetectedDocument doc;
    doc.file_path = "/tmp/demo_slides.pptx";
    doc.display_name = "demo_slides.pptx";
    doc.format = DocumentFormat::PPTX;
    doc.win_w = 1280;
    doc.win_h = 720;

    EXPECT_TRUE(session.set_document(doc, canvas, 1920, 1080, 100, 50, 1280, 720));
    EXPECT_EQ(session.current_page(), 1);
    EXPECT_EQ(session.annotated_output_path().string(), "/tmp/demo_slides.pptx");

    canvas.set_tool(ToolType::PEN);
    ASSERT_TRUE(canvas.begin_stroke(150.0, 150.0, 1.0, 10));
    ASSERT_TRUE(canvas.append_stroke_point(250.0, 250.0, 1.0, 20));
    ASSERT_TRUE(canvas.end_stroke());

    session.switch_page(3, canvas, 1920, 1080, 100, 50, 1280, 720);
    EXPECT_EQ(session.current_page(), 3);
    EXPECT_TRUE(canvas.strokes().empty());

    session.switch_page(1, canvas, 1920, 1080, 100, 50, 1280, 720);
    EXPECT_EQ(session.current_page(), 1);
    EXPECT_EQ(canvas.strokes().size(), 1u);
}

TEST(PresentationSessionTest, ClearsOnlyCommittedInkAndKeepsActiveSlideIdentity) {
    CanvasState canvas;
    PresentationSession session;
    DetectedDocument doc;
    doc.file_path = "/tmp/committed_ink.pptx";
    doc.display_name = "committed_ink.pptx";
    doc.format = DocumentFormat::PPTX;

    ASSERT_TRUE(session.set_document(doc, canvas, 1920, 1080, 0, 0, 1280, 720));
    const std::vector<std::string> slide_ids{"slide-A", "slide-B"};
    ASSERT_TRUE(session.switch_page_from_host(
        1, slide_ids, canvas, 1920, 1080, 0, 0, 1280, 720));

    canvas.set_tool(ToolType::PEN);
    ASSERT_TRUE(canvas.begin_stroke(10.0, 10.0, 1.0, 10));
    ASSERT_TRUE(canvas.append_stroke_point(20.0, 20.0, 1.0, 20));
    ASSERT_TRUE(canvas.end_stroke());
    session.sync_current_page(canvas, 1920, 1080, 0, 0, 1280, 720);
    ASSERT_FALSE(session.pages().empty());

    session.clear_saved_annotations(canvas);

    EXPECT_TRUE(canvas.strokes().empty());
    EXPECT_TRUE(session.pages().empty());
    EXPECT_TRUE(session.has_document());
    EXPECT_EQ(session.current_page(), 1);

    // New ink after a confirmed save is stored normally under the same ID.
    ASSERT_TRUE(canvas.begin_stroke(30.0, 30.0, 1.0, 30));
    ASSERT_TRUE(canvas.append_stroke_point(40.0, 40.0, 1.0, 40));
    ASSERT_TRUE(canvas.end_stroke());
    session.sync_current_page(canvas, 1920, 1080, 0, 0, 1280, 720);
    ASSERT_EQ(session.pages().size(), 1U);
    EXPECT_EQ(session.pages().at(1).slide_id, "slide-A");
    EXPECT_EQ(session.pages().at(1).strokes.size(), 1U);
}

TEST(PresentationSessionTest, FirstHostIdentitySyncDoesNotGuessOtherPagesByIndex) {
    CanvasState canvas;
    PresentationSession session;
    DetectedDocument doc;
    doc.file_path = "/tmp/first_host_identity_sync.pptx";
    doc.display_name = "first_host_identity_sync.pptx";
    doc.format = DocumentFormat::PPTX;

    ASSERT_TRUE(session.set_document(doc, canvas, 1920, 1080, 0, 0, 1280, 720));
    session.set_total_pages(2);

    auto draw = [&](double x) {
        canvas.set_tool(ToolType::PEN);
        EXPECT_TRUE(canvas.begin_stroke(x, 10.0, 1.0, 10));
        EXPECT_TRUE(canvas.append_stroke_point(x + 5.0, 15.0, 1.0, 20));
        EXPECT_TRUE(canvas.end_stroke());
    };

    // Simulate annotations created before the host supplied stable slide IDs.
    draw(10.0);
    session.switch_page(2, canvas, 1920, 1080, 0, 0, 1280, 720);
    draw(20.0);

    const std::vector<std::string> host_ids{"slide-A", "slide-B"};
    ASSERT_TRUE(session.switch_page_from_host(
        2, host_ids, canvas, 1920, 1080, 0, 0, 1280, 720));
    ASSERT_EQ(canvas.strokes().size(), 1u);
    EXPECT_DOUBLE_EQ(canvas.strokes().front().points.front().x, 20.0);

    // The old page-1 entry had no proven identity and must not be guessed.
    ASSERT_TRUE(session.switch_page_from_host(
        1, host_ids, canvas, 1920, 1080, 0, 0, 1280, 720));
    EXPECT_TRUE(canvas.strokes().empty());
}

TEST(PresentationSessionTest, HostStableSlideIdsKeepInkWhenSlidesAreReordered) {
    CanvasState canvas;
    PresentationSession session;
    DetectedDocument doc;
    doc.file_path = "/tmp/stable_slide_identity.pptx";
    doc.display_name = "stable_slide_identity.pptx";
    doc.format = DocumentFormat::PPTX;

    ASSERT_TRUE(session.set_document(doc, canvas, 1920, 1080, 0, 0, 1280, 720));
    const std::vector<std::string> initial_ids{"slide-A", "slide-B", "slide-C"};
    session.switch_page_from_host(1, initial_ids, canvas, 1920, 1080, 0, 0, 1280, 720);

    canvas.set_tool(ToolType::PEN);
    ASSERT_TRUE(canvas.begin_stroke(10.0, 10.0, 1.0, 10));
    ASSERT_TRUE(canvas.append_stroke_point(20.0, 20.0, 1.0, 20));
    ASSERT_TRUE(canvas.end_stroke());

    session.switch_page_from_host(2, initial_ids, canvas, 1920, 1080, 0, 0, 1280, 720);
    ASSERT_TRUE(canvas.begin_stroke(30.0, 30.0, 1.0, 30));
    ASSERT_TRUE(canvas.append_stroke_point(40.0, 40.0, 1.0, 40));
    ASSERT_TRUE(canvas.end_stroke());

    // The host moves slide B to the first position and slide A to the second.
    const std::vector<std::string> reordered_ids{"slide-B", "slide-A", "slide-C"};
    session.switch_page_from_host(1, reordered_ids, canvas, 1920, 1080, 0, 0, 1280, 720);
    ASSERT_EQ(canvas.strokes().size(), 1u);
    EXPECT_DOUBLE_EQ(canvas.strokes().front().points.front().x, 30.0);

    // Slide A's annotation follows its identity to position 2.
    session.switch_page_from_host(2, reordered_ids, canvas, 1920, 1080, 0, 0, 1280, 720);
    ASSERT_EQ(canvas.strokes().size(), 1u);
    EXPECT_DOUBLE_EQ(canvas.strokes().front().points.front().x, 10.0);

    // A newly inserted slide has no inherited annotation.
    const std::vector<std::string> inserted_ids{"slide-B", "slide-new", "slide-A", "slide-C"};
    session.switch_page_from_host(2, inserted_ids, canvas, 1920, 1080, 0, 0, 1280, 720);
    EXPECT_TRUE(canvas.strokes().empty());
    session.switch_page_from_host(3, inserted_ids, canvas, 1920, 1080, 0, 0, 1280, 720);
    ASSERT_EQ(canvas.strokes().size(), 1u);
    EXPECT_DOUBLE_EQ(canvas.strokes().front().points.front().x, 10.0);
}

TEST(PresentationSessionTest, HostStableSlideIdsDiscardDeletedInkAndKeepFollowingSlides) {
    CanvasState canvas;
    PresentationSession session;
    DetectedDocument doc;
    doc.file_path = "/tmp/deleted_slide_identity.pptx";
    doc.display_name = "deleted_slide_identity.pptx";
    doc.format = DocumentFormat::PPTX;

    ASSERT_TRUE(session.set_document(doc, canvas, 1920, 1080, 0, 0, 1280, 720));
    const std::vector<std::string> initial_ids{"slide-A", "slide-B", "slide-C"};
    ASSERT_TRUE(session.switch_page_from_host(
        1, initial_ids, canvas, 1920, 1080, 0, 0, 1280, 720));

    auto draw = [&](double x) {
        canvas.set_tool(ToolType::PEN);
        ASSERT_TRUE(canvas.begin_stroke(x, 10.0, 1.0, 10));
        ASSERT_TRUE(canvas.append_stroke_point(x + 5.0, 15.0, 1.0, 20));
        ASSERT_TRUE(canvas.end_stroke());
    };

    draw(10.0);
    ASSERT_TRUE(session.switch_page_from_host(
        2, initial_ids, canvas, 1920, 1080, 0, 0, 1280, 720));
    draw(20.0);
    ASSERT_TRUE(session.switch_page_from_host(
        3, initial_ids, canvas, 1920, 1080, 0, 0, 1280, 720));
    draw(30.0);

    // Delete the middle slide while the last slide is selected. Its ink must
    // follow slide C to its new index, while slide B's annotation is discarded.
    const std::vector<std::string> after_delete{"slide-A", "slide-C"};
    ASSERT_TRUE(session.switch_page_from_host(
        2, after_delete, canvas, 1920, 1080, 0, 0, 1280, 720));
    ASSERT_EQ(canvas.strokes().size(), 1u);
    EXPECT_DOUBLE_EQ(canvas.strokes().front().points.front().x, 30.0);

    ASSERT_TRUE(session.switch_page_from_host(
        1, after_delete, canvas, 1920, 1080, 0, 0, 1280, 720));
    ASSERT_EQ(canvas.strokes().size(), 1u);
    EXPECT_DOUBLE_EQ(canvas.strokes().front().points.front().x, 10.0);

    // A newly created slide must not inherit the deleted slide B's annotation.
    const std::vector<std::string> with_new_slide{"slide-A", "slide-new", "slide-C"};
    ASSERT_TRUE(session.switch_page_from_host(
        2, with_new_slide, canvas, 1920, 1080, 0, 0, 1280, 720));
    EXPECT_TRUE(canvas.strokes().empty());
    ASSERT_TRUE(session.switch_page_from_host(
        3, with_new_slide, canvas, 1920, 1080, 0, 0, 1280, 720));
    ASSERT_EQ(canvas.strokes().size(), 1u);
    EXPECT_DOUBLE_EQ(canvas.strokes().front().points.front().x, 30.0);
}

TEST(PresentationSessionTest, HostSelectionSwitchPreservesPreviousPageAndUsesNewTotal) {
    CanvasState canvas;
    PresentationSession session;

    DetectedDocument doc;
    doc.file_path = "/tmp/deckcraft_host_selection.pptx";
    doc.display_name = "deckcraft_host_selection.pptx";
    doc.format = DocumentFormat::PPTX;

    ASSERT_TRUE(session.set_document(doc, canvas, 1920, 1080, 0, 0, 1280, 720));
    session.set_total_pages(2);

    canvas.set_tool(ToolType::PEN);
    ASSERT_TRUE(canvas.begin_stroke(100.0, 100.0, 1.0, 10));
    ASSERT_TRUE(canvas.append_stroke_point(200.0, 200.0, 1.0, 20));
    ASSERT_TRUE(canvas.end_stroke());

    // DeckCraft confirma una nueva tercera diapositiva. La tinta que estaba
    // en el canvas pertenece todavía a la página 1 y debe guardarse allí.
    session.switch_page_from_host(3, 3, canvas, 1920, 1080, 0, 0, 1280, 720);
    EXPECT_EQ(session.current_page(), 3);
    EXPECT_EQ(session.total_pages(), 3);
    EXPECT_TRUE(canvas.strokes().empty());

    // Al volver a la página 1, el trazo original debe seguir allí.
    session.switch_page_from_host(1, 3, canvas, 1920, 1080, 0, 0, 1280, 720);
    ASSERT_EQ(canvas.strokes().size(), 1u);
    EXPECT_EQ(canvas.strokes().front().points.size(), 2u);

    // Una selección del host también puede reducir el total; el índice nuevo
    // se aplica después de persistir el canvas anterior.
    session.switch_page_from_host(2, 2, canvas, 1920, 1080, 0, 0, 1280, 720);
    EXPECT_EQ(session.current_page(), 2);
    EXPECT_EQ(session.total_pages(), 2);
}

TEST(PresentationSessionTest, InsertingSlideAfterCurrentShiftsLaterAnnotations) {
    CanvasState canvas;
    PresentationSession session;

    DetectedDocument doc;
    doc.file_path = "/tmp/demo_slides.pptx";
    doc.display_name = "demo_slides.pptx";
    doc.format = DocumentFormat::PPTX;
    doc.win_w = 1280;
    doc.win_h = 720;

    ASSERT_TRUE(session.set_document(doc, canvas, 1920, 1080, 100, 50, 1280, 720));
    session.set_total_pages(4);
    ASSERT_EQ(session.total_pages(), 4);

    auto draw_stroke = [&](double y) {
        canvas.set_tool(ToolType::PEN);
        EXPECT_TRUE(canvas.begin_stroke(150.0, y, 1.0, 10));
        EXPECT_TRUE(canvas.append_stroke_point(250.0, y, 1.0, 20));
        EXPECT_TRUE(canvas.end_stroke());
    };

    // Page 3 is visible; page 4 already has ink from an earlier pass.
    session.switch_page(3, canvas, 1920, 1080, 100, 50, 1280, 720);
    ASSERT_EQ(session.current_page(), 3);
    draw_stroke(150.0);
    session.switch_page(4, canvas, 1920, 1080, 100, 50, 1280, 720);
    draw_stroke(250.0);
    session.switch_page(3, canvas, 1920, 1080, 100, 50, 1280, 720);
    draw_stroke(350.0);
    ASSERT_EQ(canvas.strokes().size(), 2u);

    const int inserted = session.insert_page_after_current(
        canvas, 1920, 1080, 100, 50, 1280, 720);

    EXPECT_EQ(inserted, 4);
    EXPECT_EQ(session.current_page(), 4);
    EXPECT_EQ(session.total_pages(), 5);
    EXPECT_TRUE(canvas.strokes().empty());

    session.switch_page(3, canvas, 1920, 1080, 100, 50, 1280, 720);
    EXPECT_EQ(canvas.strokes().size(), 2u);  // original page 3 ink preserved
    session.switch_page(5, canvas, 1920, 1080, 100, 50, 1280, 720);
    EXPECT_EQ(canvas.strokes().size(), 1u);  // previously page 4 ink moved here
    session.switch_page(4, canvas, 1920, 1080, 100, 50, 1280, 720);
    EXPECT_TRUE(canvas.strokes().empty());   // the inserted slide is blank
}

TEST(PresentationSessionTest, UnresolvedDetectedPresentationIsNotAnnotatable) {
    // Un .pptx detectado solo por título (sin ruta accesible en el host) debe
    // conservar su formato para la UI, pero no habilitar guardado/anotación.
    DetectedDocument doc;
    doc.display_name = "Presentación1.pptx";
    doc.format = DocumentFormat::PPTX;
    doc.window_title = "Presentación1.pptx \xE2\x80\x94 ONLYOFFICE";

    EXPECT_FALSE(doc.valid());

    CanvasState canvas;
    PresentationSession session;
    EXPECT_FALSE(session.set_document(doc, canvas, 1920, 1080, 0, 0, 1280, 720));
    EXPECT_FALSE(session.has_document());
}

TEST(VisualPageMatcherTest, MatchesClosestPageThumbnail) {
    GrayThumbnail t1{4, 4, {
        10, 10, 200, 200,
        10, 10, 200, 200,
        10, 10, 200, 200,
        10, 10, 200, 200
    }};
    GrayThumbnail t2{4, 4, {
        220, 220, 20, 20,
        220, 220, 20, 20,
        20, 20, 220, 220,
        20, 20, 220, 220
    }};

    VisualPageMatcher matcher;
    matcher.set_thumbnails({t1, t2});

    // Slightly dimmed version of page 2
    GrayThumbnail capture{4, 4, {
        200, 200, 30, 30,
        200, 200, 30, 30,
        30, 30, 200, 200,
        30, 30, 200, 200
    }};

    const auto matched = matcher.match_page(capture, 0.7);
    ASSERT_TRUE(matched.has_value());
    EXPECT_EQ(*matched, 2);
}

}  // namespace
}  // namespace mint_ink


TEST(PluginOriginTest, AcceptsDesktopEditorsOriginsAndRejectsWebPages) {
    // ONLYOFFICE Desktop Editors envía «file://» desde el complemento instalado.
    EXPECT_TRUE(mint_ink::is_trusted_plugin_origin("file://"));
    EXPECT_TRUE(mint_ink::is_trusted_plugin_origin("null"));
    EXPECT_FALSE(mint_ink::is_trusted_plugin_origin(""));
    EXPECT_FALSE(mint_ink::is_trusted_plugin_origin("https://example.com"));
    EXPECT_FALSE(mint_ink::is_trusted_plugin_origin("http://127.0.0.1:17643"));
}

TEST(VisualPageMatcherTest, FullscreenProjectionIgnoresLetterboxBars) {
    // Diapositiva 16:9 de 320x180 proyectada en un monitor 320x200.
    auto slide = [](int w, int h, int screen_h, bool left_block) {
        std::vector<uint8_t> px(static_cast<std::size_t>(w) * screen_h * 4, 0);
        const int top = (screen_h - h) / 2;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const bool dark = left_block ? x < w / 4 : (x > w / 2 && y > h / 3);
                const std::size_t o = (static_cast<std::size_t>(y + top) * w + x) * 4;
                px[o] = px[o + 1] = px[o + 2] = dark ? 40 : 255;
            }
        }
        return px;
    };
    const auto one = slide(320, 180, 180, true);
    const auto two = slide(320, 180, 180, false);
    mint_ink::VisualPageMatcher matcher;
    matcher.set_thumbnails({mint_ink::VisualPageMatcher::downsample_bgra(one.data(), 320, 180, 1280),
                            mint_ink::VisualPageMatcher::downsample_bgra(two.data(), 320, 180, 1280)});

    const auto first = slide(320, 180, 200, true);
    const auto second = slide(320, 180, 200, false);
    EXPECT_EQ(matcher.match_page_fullscreen(first.data(), 320, 200, 1280), std::optional<int>(1));
    EXPECT_EQ(matcher.match_page_fullscreen(second.data(), 320, 200, 1280), std::optional<int>(2));
}

TEST(SlideSequenceCacheTest, ReusesSequenceOnlyWhileActiveSlideStillMatches) {
    mint_ink::SlideSequenceCache cache;
    const auto now = mint_ink::SlideSequenceCache::Clock::now();
    EXPECT_EQ(cache.find(L"a.pptx", 3, 1, "256", now), nullptr);

    const std::vector<std::string> ids{"256", "257", "258"};
    cache.store(L"a.pptx", ids, now);
    const auto* hit = cache.find(L"a.pptx", 3, 2, "257", now);
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(*hit, ids);

    EXPECT_EQ(cache.find(L"b.pptx", 3, 2, "257", now), nullptr);  // otro documento
    EXPECT_EQ(cache.find(L"a.pptx", 4, 2, "257", now), nullptr);  // añadida
    EXPECT_EQ(cache.find(L"a.pptx", 3, 1, "257", now), nullptr);  // movida
    EXPECT_EQ(cache.find(L"a.pptx", 3, 0, "257", now), nullptr);  // sin índice
    EXPECT_EQ(cache.find(L"a.pptx", 3, 2, "257",
                         now + mint_ink::SlideSequenceCache::kMaxAge + std::chrono::seconds(1)),
              nullptr);
}

namespace {

// Página con "texto" pseudoaleatorio propio de cada semilla.
mint_ink::GrayThumbnail make_pdf_page(unsigned seed) {
    mint_ink::GrayThumbnail page{384, 543, std::vector<uint8_t>(384 * 543, 255)};
    for (int y = 30; y < 500; y += 12) {
        for (int x = 30; x < 354; x += 8) {
            seed = seed * 1103515245u + 12345u;
            if ((seed >> 16) % 3 == 0) continue;
            for (int dy = 0; dy < 6; ++dy) {
                for (int dx = 0; dx < 6; ++dx) page.pixels[(y + dy) * 384 + x + dx] = 20;
            }
        }
    }
    return page;
}

}  // namespace

TEST(PdfPageLocator, FindsBothPartialPagesOfAScrolledView) {
    const std::vector<mint_ink::GrayThumbnail> pages{
        make_pdf_page(1), make_pdf_page(2), make_pdf_page(3)};
    mint_ink::GrayThumbnail screen{900, 600, std::vector<uint8_t>(900 * 600, 244)};
    const auto paste = [&](const mint_ink::GrayThumbnail& page, int left, int top) {
        for (int y = std::max(0, -top); y < page.height && top + y < screen.height; ++y) {
            for (int x = 0; x < page.width; ++x) {
                screen.pixels[(top + y) * screen.width + left + x] = page.pixels[y * page.width + x];
            }
        }
    };
    paste(pages[1], 250, -300);
    paste(pages[2], 250, -300 + 543 + 14);

    auto found = mint_ink::locate_pdf_pages(screen, pages, 400.0);
    ASSERT_EQ(found.size(), 2u);
    std::sort(found.begin(), found.end(),
              [](const auto& a, const auto& b) { return a.page < b.page; });
    EXPECT_EQ(found[0].page, 2);
    EXPECT_NEAR(found[0].x, 250.0, 2.0);
    EXPECT_NEAR(found[0].y, -300.0, 2.0);
    EXPECT_NEAR(found[0].width, 384.0, 3.0);
    EXPECT_EQ(found[1].page, 3);
    EXPECT_NEAR(found[1].y, 257.0, 2.0);
}

TEST(PdfPageLocator, DoesNotGuessBetweenIdenticalPages) {
    const std::vector<mint_ink::GrayThumbnail> pages{make_pdf_page(7), make_pdf_page(7)};
    mint_ink::GrayThumbnail screen{900, 600, std::vector<uint8_t>(900 * 600, 244)};
    for (int y = 0; y < 543; ++y) {
        for (int x = 0; x < 384; ++x) {
            screen.pixels[(y + 20) * 900 + x + 250] = pages[0].pixels[y * 384 + x];
        }
    }
    EXPECT_TRUE(mint_ink::locate_pdf_pages(screen, pages, 400.0).empty());
}
