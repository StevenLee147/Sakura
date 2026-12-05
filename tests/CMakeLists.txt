cmake_minimum_required(VERSION 3.25)

# ─── SakuraTests ─────────────────────────────────────────────────────────────
add_executable(SakuraTests
    test_main.cpp
    test_play_session.cpp
    test_persistence.cpp
    test_achievement_manager.cpp
    test_approach_visuals.cpp
    test_chart_loader_builtin.cpp
    test_frame_input_buffer.cpp
    test_pp_calculator.cpp
    test_score.cpp
    test_judge.cpp
    test_tutorial_data.cpp
    test_chart_loader_legacy.cpp
    test_record_script.cpp
    test_synergy_v3.cpp
    test_time_stretch.cpp
    test_sakura_archive.cpp
    test_video_and_clock.cpp
    test_v1_stress.cpp
    test_online_v110.cpp
    test_market_sync_v120.cpp
    test_v130_feel_and_charts.cpp
    test_v140_course_daily_collections.cpp
    test_v150_skins_and_stage_v4.cpp
    test_v160_ghost_and_arena.cpp
    test_v170_converter_and_vol4.cpp
    test_v200_updater_and_career.cpp
    test_v210_auth_persistence.cpp
    test_v220_transport_and_arena.cpp
    test_v230_ui_and_select_ux.cpp
    test_v240_audio_and_sfx.cpp
    test_v250_rivals_and_social.cpp
    test_v300_season_and_vol5.cpp
    test_v310_roaming_auth_resilience.cpp
    test_v320_websocket_and_arena_rt.cpp
    test_v330_market_preview_and_range.cpp
    test_v340_scroll_ui_and_layout.cpp
    test_v350_stereo_sfx_and_loudness.cpp
    test_v360_mods_and_hud.cpp
    test_v370_replay_scrub_and_analytics.cpp
    test_v400_atelier_waveform_and_batch.cpp
    test_v410_encoding_and_font_fallback.cpp
    test_v420_icons_and_ui_atlas.cpp
    test_v430_native_4k_and_hidpi.cpp
    test_v440_ui_editor_and_settings.cpp
    test_v450_ui_select_and_online_hub.cpp
    test_v460_navigation_tooltips_palette.cpp
    test_v470_stage_4k_vfx_and_transitions.cpp
    test_v480_tempo_ai_and_importer_pro.cpp
    test_v490_visual_qa_and_4k_perf.cpp
    test_v500_ultimate_4k_release_gate.cpp
)

target_compile_definitions(SakuraTests PRIVATE
    SAKURA_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

target_link_libraries(SakuraTests PRIVATE
    sakura-game-logic
)

target_compile_features(SakuraTests PRIVATE cxx_std_20)

add_test(NAME SakuraTests COMMAND SakuraTests)
