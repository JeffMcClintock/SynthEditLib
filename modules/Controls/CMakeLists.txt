cmake_minimum_required(VERSION 3.30)

project(Controls)

gmpi_plugin(
	PROJECT_NAME ${PROJECT_NAME}
	HAS_DSP
	HAS_GUI
	IS_OFFICIAL_MODULE
	SOURCE_FILES
	  KnobGui.cpp
	  ButtonGui.cpp
	  SliderGui.cpp
	  HSliderGui.cpp
	  ModWheelGui.cpp
	  LEDGui.cpp
	  BumpGui.cpp
	  PanelGroupGui.cpp
      PlainImageGui.cpp
	  Rectangle2Gui.cpp
	  ${GMPI_UI_SDK}/helpers/ImageCache.cpp
	  ${GMPI_UI_SDK}/helpers/ImageMetadata.cpp
	  ${GMPI_UI_SDK}/helpers/Timer.cpp
	  VUMeterGui.cpp
	  BarLEDMeterGui.cpp
	  PostItGui.cpp
	  StructureGroupGui.cpp
	  TextEntryGui.cpp
	  TextEntry.cpp
      LabelGui.cpp
	  Scope4.cpp
	  Scope4Gui.cpp
)
