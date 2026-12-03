# Generates a 2048x1024 map with 400 provinces, then loads it again with --info (which validates).
execute_process(COMMAND ${MAPGEN} --out ${OUT} --width 2048 --height 1024 --provinces 400 --seed 7
                RESULT_VARIABLE gen_result)
if(NOT gen_result EQUAL 0)
    message(FATAL_ERROR "mapgen generation failed (${gen_result})")
endif()
execute_process(COMMAND ${MAPGEN} --info ${OUT} RESULT_VARIABLE info_result)
# A close view of a region (--preview-crop, Geo-19), and a crop that is empty: a usage error.
set(CROP_PNG ${OUT}.crop.png)
execute_process(COMMAND ${MAPGEN} --info ${OUT} --preview ${CROP_PNG} --preview-crop 100 50 400 250
                RESULT_VARIABLE crop_result)
execute_process(COMMAND ${MAPGEN} --info ${OUT} --preview ${CROP_PNG}.bad --preview-crop 400 50 100 250
                RESULT_VARIABLE bad_crop_result OUTPUT_QUIET ERROR_QUIET)
set(crop_written FALSE)
if(EXISTS ${CROP_PNG})
    set(crop_written TRUE)
endif()
file(REMOVE ${OUT} ${CROP_PNG} ${CROP_PNG}.bad)
if(NOT info_result EQUAL 0)
    message(FATAL_ERROR "mapgen --info failed (${info_result})")
endif()
if(NOT crop_result EQUAL 0 OR NOT crop_written)
    message(FATAL_ERROR "mapgen --preview-crop failed (${crop_result})")
endif()
if(NOT bad_crop_result EQUAL 2)
    message(FATAL_ERROR "mapgen accepted an empty --preview-crop (${bad_crop_result})")
endif()
