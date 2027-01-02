find_package(Threads REQUIRED)

add_library(patriarch_mapdata STATIC
    include/pat/mapdata/graph_export.hpp
    graph_export.cpp
    import_fields.hpp
    include/pat/mapdata/map_data.hpp
    include/pat/mapdata/map_format.hpp
    include/pat/mapdata/geo_projection.hpp
    include/pat/mapdata/map_gen.hpp
    include/pat/mapdata/map_import.hpp
    include/pat/mapdata/map_migrate.hpp
    include/pat/mapdata/map_places.hpp
    include/pat/mapdata/map_stats.hpp
    include/pat/mapdata/map_validate.hpp
    include/pat/mapdata/nature_layer.hpp
    include/pat/mapdata/physical_fixes.hpp
    include/pat/mapdata/provenance_json.hpp
    include/pat/mapdata/physical_layer.hpp
    include/pat/mapdata/pmd2_container.hpp
    include/pat/mapdata/province_layer.hpp
    include/pat/mapdata/rivers.hpp
    include/pat/mapdata/roads.hpp
    include/pat/mapdata/vegetation.hpp
    map_format.cpp
    geo_projection.cpp
    map_gen.cpp
    map_import.cpp
    map_migrate.cpp
    map_places.cpp
    polity_lettering.cpp
    map_validate.cpp
    nature_layer.cpp
    physical_fixes.cpp
    provenance_json.cpp
    physical_layer.cpp
    pmd2_container.cpp
    province_layer.cpp
    province_zones.cpp
    rivers.cpp
    roads.cpp
    vegetation.cpp)
add_library(patriarch::mapdata ALIAS patriarch_mapdata)

# Definition readers need map keys, graph records and landmark types without the
# offline map import, generation and storage code.
add_library(patriarch_map_types INTERFACE)
add_library(patriarch::map_types ALIAS patriarch_map_types)
target_link_libraries(patriarch_map_types INTERFACE patriarch::core)
target_include_directories(patriarch_map_types INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
# Map data depends on core only: it is shared by the offline tools and the game, never by sim.
# The generator (map_gen.cpp) and the stage-2 geodata import (map_import.cpp) are offline tooling and
# use floating point and threads, as does the vegetation generator (vegetation.cpp); geo_projection.cpp
# is floating point for tools and the UI; the PMD2
# container (pmd2_container.cpp) uses threads for optional parallel tile coding, and the layer checks
# of loading (physical_layer.cpp, province_layer.cpp) for row bands whose result does not depend on
# the thread count (Geo-18); nothing else.
target_link_libraries(patriarch_mapdata PUBLIC patriarch::map_types PRIVATE Threads::Threads)

patriarch_set_target_options(patriarch_mapdata)
set_target_properties(patriarch_mapdata PROPERTIES FOLDER "src")
