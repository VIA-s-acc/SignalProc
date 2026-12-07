include(${PROJECT_SOURCE_DIR}/cmake/EmbedText.cmake)
signals_embed_text(${PROJECT_SOURCE_DIR}/resources/themes/dark.toml ${CMAKE_CURRENT_BINARY_DIR}/theme_dark.cpp kSignalsThemeDark)
signals_embed_text(${PROJECT_SOURCE_DIR}/resources/themes/light.toml ${CMAKE_CURRENT_BINARY_DIR}/theme_light.cpp kSignalsThemeLight)
signals_embed_text(${PROJECT_SOURCE_DIR}/resources/theory/explain/haar.toml ${CMAKE_CURRENT_BINARY_DIR}/explain_haar.cpp kSignalsExplainHaar)
signals_embed_text(${PROJECT_SOURCE_DIR}/resources/theory/explain/haar.en.toml ${CMAKE_CURRENT_BINARY_DIR}/explain_haar_en.cpp kSignalsExplainHaarEn)

add_library(signals_tui STATIC
  run.cpp
  app_screens.cpp
  docs.cpp
  widgets/format.cpp
  widgets/list_window.cpp
  widgets/scroll.cpp
  widgets/screen_util.cpp
  widgets/bank_diagram.cpp
  widgets/plot.cpp
  widgets/axis_zoom.cpp
  widgets/document.cpp
  widgets/heatmap.cpp
  widgets/zplane.cpp
  theme/theme.cpp
  term/caps.cpp
  term/external.cpp
  data/pyramid.cpp
  data/user_filters.cpp
  data/session.cpp
  data/learn_state.cpp
  data/library.cpp
  jobs/jobs.cpp
  monitor/sampler_common.cpp
  monitor/monitor.cpp
  shell/layout.cpp
  shell/panel.cpp
  shell/shell.cpp
  shell/start_panel.cpp
  render/svg_frame.cpp
  shell/status.cpp
  shell/help.cpp
  shell/placeholder.cpp
  shell/palette.cpp
  shell/overlays.cpp
  shell/ticker.cpp
  shell/plot_zoom.cpp
  shell/plot_export.cpp
  shell/subtabs.cpp
  shell/errors.cpp
  screens/signal_model.cpp
  screens/signal_screen.cpp
  screens/region_ui.cpp
  screens/filters_model.cpp
  screens/filters_screen.cpp
  screens/explain_model.cpp
  screens/diagram_model.cpp
  screens/diagram_screen.cpp
  screens/resample_model.cpp
  screens/resample_screen.cpp
  screens/tempo_model.cpp
  screens/tempo_screen.cpp
  screens/learn_screen.cpp
  screens/explain_screen.cpp
  screens/theory_navigator.cpp
  screens/theory_screen.cpp
  screens/publish_util.cpp
  screens/designer_model.cpp
  screens/designer_screen.cpp
  screens/decomposition_model.cpp
  screens/spectrum_model.cpp
  screens/spectrum_screen.cpp
  screens/processing_model.cpp
  screens/processing_screen.cpp
  screens/pipeline_model.cpp
  screens/pipeline_canvas.cpp
  screens/pipeline_screen.cpp
  screens/decomposition_screen.cpp
  screens/matrix_model.cpp
  screens/matrix_screen.cpp
  term/check_screen.cpp
  monitor/resources_panel.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/theme_dark.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/theme_light.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/explain_haar.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/explain_haar_en.cpp
)
target_include_directories(signals_tui PUBLIC ${PROJECT_SOURCE_DIR}/src)
find_package(Threads REQUIRED)
target_link_libraries(signals_tui
  PUBLIC signals_core signals_io signals_svg signals_audio signals_i18n signals_theory signals_pipeline signals_learn signals_python ftxui::component ftxui::dom ftxui::screen Threads::Threads
  PRIVATE tomlplusplus::tomlplusplus fmt::fmt)
target_compile_definitions(signals_tui PRIVATE SIGNALS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
signals_configure_target(signals_tui)
if(APPLE)
  target_sources(signals_tui PRIVATE monitor/sampler_macos.cpp)
elseif(WIN32)
  target_sources(signals_tui PRIVATE monitor/sampler_windows.cpp)
  target_link_libraries(signals_tui PRIVATE ntdll psapi)
else()
  target_sources(signals_tui PRIVATE monitor/sampler_linux.cpp)
endif()
