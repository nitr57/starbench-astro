# SPDX-License-Identifier: GPL-3.0-or-later
# No network or third-party measurements in tests. Real model names exercise matching and
# saved identifiers. All responses below are artificial and only used by CTest.
set(_curves "${PROJECT_BINARY_DIR}/tests/spcc-fixture/siril-spcc-database")

function(test_profile file type model maker name)
    set(axis "401,450,490,510,550,590,630,660,699")
    set(entries "")
    if(type MATCHES "^(OSC_SENSOR|MONO_FILTER)$")
        set(channels Red Green Blue)
    else()
        set(channels single)
    endif()
    foreach(channel IN LISTS channels)
        set(label "${name}")
        set(extra "")
        if(channel STREQUAL "Red")
            set(values "0,0,0.02,0.04,0.08,0.35,0.9,0.7,0.1")
        elseif(channel STREQUAL "Green")
            set(values "0,0.1,0.5,0.8,0.9,0.4,0.06,0.03,0")
        elseif(channel STREQUAL "Blue")
            set(values "0.2,0.9,0.7,0.4,0.1,0.03,0.02,0.01,0")
        else()
            set(values "0.1,0.6,0.9,0.9,0.3,0.2,0.6,0.9,0.2")
        endif()
        if(NOT channel STREQUAL "single")
            string(TOUPPER "${channel}" upper)
            set(extra "\"channel\":\"${upper}\",")
            if(name MATCHES "^(Baader|Example)$")
                string(SUBSTRING "${channel}" 0 1 channel)
            endif()
            string(APPEND label " ${channel}")
        endif()
        list(APPEND entries
            "{\"type\":\"${type}\",\"model\":\"${model}\",\"manufacturer\":\"${maker}\",
              \"name\":\"${label}\",${extra}\"dataQualityMarker\":2,\"version\":1,
              \"dataSource\":\"https://example.invalid/synthetic\",
              \"wavelength\":{\"units\":\"nm\",\"value\":[${axis}]},
              \"values\":{\"range\":1,\"value\":[${values}]}}")
    endforeach()
    list(JOIN entries "," body)
    file(WRITE "${_curves}/${file}.json" "[${body}]\n")
endfunction()

foreach(chip 071 178 183 193 224 269 294 385 410 455 462 482 533 571 585 662 676 678 715)
    test_profile(osc_sensors/Sony_IMX${chip} OSC_SENSOR "Sony IMX${chip}" Sony "Sony IMX${chip}")
endforeach()
foreach(chip 178 183 492 585)
    test_profile(mono_sensors/Sony_IMX${chip}_mono MONO_SENSOR "Sony IMX${chip} (mono)"
        Sony "Sony IMX${chip} (mono)")
endforeach()
foreach(chip 1603ME 16200 16803 3200 8300)
    test_profile(mono_sensors/Kodak_KAF-${chip} MONO_SENSOR "Kodak KAF-${chip}"
        Kodak "Kodak KAF-${chip}")
endforeach()
test_profile(mono_sensors/onsemi_KAF-09000 MONO_SENSOR "onsemi KAF-09000" onsemi "KAF-09000")
test_profile(osc_sensors/Canon_EOS20D OSC_SENSOR "Canon EOS 20D" Canon "Canon EOS 20D")
test_profile(osc_sensors/ZWO_Seestar_S50 OSC_SENSOR "ZWO Seestar S50" ZWO "Seestar S50")
test_profile(osc_sensors/ZWO_Seestar_S50_Pro OSC_SENSOR "ZWO Seestar S50 Pro" ZWO "Seestar S50 Pro")
test_profile(osc_filters/OPTOLONG_L-PRO_Light_Pollution OSC_FILTER
    "Optolong L-Pro Light Pollution" Optolong "Optolong L-Pro")
test_profile(osc_filters/ZWO_Duo-Band_cleaned OSC_FILTER "ZWO Duo-Band" ZWO "ZWO Duo-Band")
test_profile(osc_filters/Canon_LPF OSC_LPF "Canon LPF" "N/A" "Canon EOS 350D blocking filter")
test_profile(osc_filters/Baader_BCF OSC_LPF "Baader BCF" "N/A" "Baader BCF astromod LPF")
test_profile(mono_filters/Baader_LRGB MONO_FILTER "Baader LRGB Filters" Baader "Baader")
test_profile(mono_filters/Astronomik_DeepSky_RGB MONO_FILTER "Astronomik Deep Sky RGB"
    Astronomik "Astronomik Deep Sky RGB")
test_profile(wb_refs/Average_spiral_galaxy WB_REF avgspiral "Test" "Average Spiral Galaxy")
test_profile(mono_sensors/Sony_IMX MONO_SENSOR "Sony IMX" Sony "Sony IMX411/455/461/533/571")
test_profile(mono_filters/Example_RGB MONO_FILTER "Example RGB" Example "Example")
foreach(class O B K M)
    test_profile(wb_refs/Star_${class}5v WB_REF "Star, type ${class}5(v)" "Synthetic Pickles"
        "Star, type ${class}5(v)")
endforeach()
unset(_curves)
