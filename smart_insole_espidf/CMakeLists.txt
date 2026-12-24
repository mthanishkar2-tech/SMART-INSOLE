cmake_minimum_required(VERSION 3.16)

# ESP-IDF requires IDF_PATH to be set — this is done automatically
# by opening the "ESP-IDF 5.1 CMD" terminal from the Start Menu.
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Project name
project(smart_insole)
