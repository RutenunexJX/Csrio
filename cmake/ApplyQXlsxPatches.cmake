foreach(patch IN ITEMS absolute-opc-targets summary-rows-above freeze-filter
                       deterministic-properties internal-hyperlinks internal-link-location encoded-png)
    set(PATCH_FILE "${CMAKE_CURRENT_LIST_DIR}/patches/qxlsx-${patch}.patch")
    include("${CMAKE_CURRENT_LIST_DIR}/ApplyPatch.cmake")
endforeach()
