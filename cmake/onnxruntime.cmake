# ONNX Runtime (MIT, https://github.com/microsoft/onnxruntime), used only as
# its released CPU build: configure downloads the pinned archive for this
# platform and checks its SHA-256. It runs the label orientation model (below).
#
# Defines the imported target `onnxruntime`, ONNXRUNTIME_DLL (the shared
# library to ship) and ONNXRUNTIME_DLL_NAME (the name it's loaded by: its
# SONAME / install name, e.g. libonnxruntime.1.dylib), and stages its LICENSE and ThirdPartyNotices in
# <build>/onnxruntime-licenses for package.sh.
#
# The model: PaddleOCR's PP-LCNet_x1_0_doc_ori (Apache-2.0), a 4-way document
# orientation classifier (0/90/180/270), in ONNX from PaddlePaddle on Hugging
# Face, pinned to a revision and checked. It's built into the app as a Qt
# resource (:/models/doc_ori.onnx); see src/LabelOrientation.h.

set(ONNXRUNTIME_VERSION "1.32.0")
if(WIN32)
    set(_ort_asset "win-x64-${ONNXRUNTIME_VERSION}.zip")
    set(ONNXRUNTIME_SHA256 "aaa1d04fcf86bd31e84b90bc0cbde80e632bd0720dcc5d8ba05c4fe45c09d127")
    set(_ort_lib "lib/onnxruntime.dll")
    set(ONNXRUNTIME_DLL_NAME "onnxruntime.dll")
elseif(APPLE)
    set(_ort_asset "osx-arm64-${ONNXRUNTIME_VERSION}.tgz")
    set(ONNXRUNTIME_SHA256 "8ddca23f532b9d4fbb279ba9b08dab6c0ac94fdc9aec2eb44a1db7049216c043")
    set(_ort_lib "lib/libonnxruntime.${ONNXRUNTIME_VERSION}.dylib")
    set(ONNXRUNTIME_DLL_NAME "libonnxruntime.1.dylib")
else()
    set(_ort_asset "linux-x64-${ONNXRUNTIME_VERSION}.tgz")
    set(ONNXRUNTIME_SHA256 "bb169b7e374731730d2ae406fb39de7be4b315f413a9132efe896261c31bb503")
    set(_ort_lib "lib/libonnxruntime.so.${ONNXRUNTIME_VERSION}")
    set(ONNXRUNTIME_DLL_NAME "libonnxruntime.so.1")
endif()

set(DOC_ORI_REVISION "7330ab7039123e46af2dc03154b9969aa412c61d")
set(DOC_ORI_SHA256 "af9a0a4f317ff0709ce752067807f819cb15d883f8ecad89f28df1c6ee2d9c92")

include(FetchContent)
FetchContent_Declare(onnxruntime
    URL "https://github.com/microsoft/onnxruntime/releases/download/v${ONNXRUNTIME_VERSION}/onnxruntime-${_ort_asset}"
    URL_HASH "SHA256=${ONNXRUNTIME_SHA256}"
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
FetchContent_MakeAvailable(onnxruntime)
set(_ort_root "${onnxruntime_SOURCE_DIR}")
set(_ort_need ${_ort_lib} include/onnxruntime_cxx_api.h LICENSE ThirdPartyNotices.txt)
if(WIN32)
    list(APPEND _ort_need lib/onnxruntime.lib)
endif()
foreach(_f ${_ort_need})
    if(NOT EXISTS "${_ort_root}/${_f}")
        message(FATAL_ERROR "onnxruntime: ${_ort_root} has no ${_f}")
    endif()
endforeach()

add_library(onnxruntime SHARED IMPORTED)
set_target_properties(onnxruntime PROPERTIES
    IMPORTED_LOCATION "${_ort_root}/${_ort_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${_ort_root}/include")
if(WIN32)
    set_target_properties(onnxruntime PROPERTIES IMPORTED_IMPLIB "${_ort_root}/lib/onnxruntime.lib")
else()
    set_target_properties(onnxruntime PROPERTIES IMPORTED_SONAME "${ONNXRUNTIME_DLL_NAME}")
endif()
set(ONNXRUNTIME_DLL "${_ort_root}/${_ort_lib}")

set(_ort_lic "${CMAKE_BINARY_DIR}/onnxruntime-licenses")
file(REMOVE_RECURSE "${_ort_lic}")
file(COPY "${_ort_root}/LICENSE" "${_ort_root}/ThirdPartyNotices.txt" DESTINATION "${_ort_lic}")
file(WRITE "${_ort_lic}/VERSION" "${ONNXRUNTIME_VERSION}\n")

# The model, downloaded once into the build tree.
set(DOC_ORI_MODEL "${CMAKE_BINARY_DIR}/models/doc_ori.onnx")
if(NOT EXISTS "${DOC_ORI_MODEL}")
    file(DOWNLOAD
        "https://huggingface.co/PaddlePaddle/PP-LCNet_x1_0_doc_ori_onnx/resolve/${DOC_ORI_REVISION}/inference.onnx"
        "${DOC_ORI_MODEL}"
        EXPECTED_HASH "SHA256=${DOC_ORI_SHA256}"
        STATUS _st)
    list(GET _st 0 _code)
    if(NOT _code EQUAL 0)
        file(REMOVE "${DOC_ORI_MODEL}")
        message(FATAL_ERROR "label orientation model: download failed: ${_st}")
    endif()
endif()
file(WRITE "${_ort_lic}/PP-LCNet_x1_0_doc_ori.txt"
"PP-LCNet_x1_0_doc_ori (document image orientation classification), PaddleOCR,
https://huggingface.co/PaddlePaddle/PP-LCNet_x1_0_doc_ori_onnx (revision ${DOC_ORI_REVISION}).
Copyright PaddlePaddle Authors. Licensed under the Apache License, Version 2.0:
https://www.apache.org/licenses/LICENSE-2.0
")
file(WRITE "${_ort_lic}/MobileSAM.txt"
"MobileSAM (Faster Segment Anything), https://github.com/ChaoningZhang/MobileSAM
(commit f706ad9, weights/mobile_sam.pt). Copyright the MobileSAM authors.
Licensed under the Apache License, Version 2.0:
https://www.apache.org/licenses/LICENSE-2.0
Converted to ONNX by OpenScope's tools/sam_export.py; the image encoder's
LayerNorm2d is written as 1x1 convolutions computing the same mean and
variance.
")
