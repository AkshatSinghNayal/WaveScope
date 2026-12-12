set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_executable(wavescope-gui
  main.cpp
  main_window.hpp
  main_window.cpp
  waveform_widget.hpp
  waveform_widget.cpp
  load_worker.hpp
  load_worker.cpp
)

target_link_libraries(wavescope-gui
  PRIVATE
    wavescope
    Qt6::Widgets
    wavescope_warnings
)
