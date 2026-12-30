get_filename_component(_rainy_dir "${CMAKE_CURRENT_LIST_FILE}" PATH)

if (EXISTS "${_rainy_dir}/rainy-toolkitDependencies.cmake")
    include("${_rainy_dir}/rainy-toolkitDependencies.cmake")
endif ()
include("${_rainy_dir}/rainy-toolkitTargets.cmake")

include("${_rainy_dir}/utility.cmake")
include("${_rainy_dir}/automoc.cmake")

unset(_rainy_dir)
