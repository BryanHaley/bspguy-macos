# Builds a macOS icon from a single png. Usage: cmake -P make_icns.cmake <src.png> <dest.icns>

set(SRC_PNG ${CMAKE_ARGV3})
set(DST_ICNS ${CMAKE_ARGV4})

get_filename_component(WORK_DIR ${DST_ICNS} DIRECTORY)
set(ICONSET ${WORK_DIR}/bspguy.iconset)

file(REMOVE_RECURSE ${ICONSET})
file(MAKE_DIRECTORY ${ICONSET})

# name/size pairs iconutil expects
set(ICON_VARIANTS
	icon_16x16.png:16      icon_16x16@2x.png:32
	icon_32x32.png:32      icon_32x32@2x.png:64
	icon_128x128.png:128   icon_128x128@2x.png:256
	icon_256x256.png:256   icon_256x256@2x.png:512
	icon_512x512.png:512
)

foreach(VARIANT ${ICON_VARIANTS})
	string(REPLACE ":" ";" PARTS ${VARIANT})
	list(GET PARTS 0 NAME)
	list(GET PARTS 1 SIZE)

	execute_process(
		COMMAND sips -z ${SIZE} ${SIZE} ${SRC_PNG} --out ${ICONSET}/${NAME}
		OUTPUT_QUIET ERROR_QUIET
		RESULT_VARIABLE SIPS_RESULT
	)
	if(NOT SIPS_RESULT EQUAL 0)
		message(FATAL_ERROR "sips failed to scale ${SRC_PNG} to ${SIZE}x${SIZE}")
	endif()
endforeach()

execute_process(
	COMMAND iconutil -c icns ${ICONSET} -o ${DST_ICNS}
	RESULT_VARIABLE ICONUTIL_RESULT
)
if(NOT ICONUTIL_RESULT EQUAL 0)
	message(FATAL_ERROR "iconutil failed to build ${DST_ICNS}")
endif()

file(REMOVE_RECURSE ${ICONSET})
