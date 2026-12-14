# ONNX Runtime (MIT, https://github.com/microsoft/onnxruntime), used only as
# its released CPU build: configure downloads the pinned Windows archive and
# checks its SHA-256. It runs the label orientation model (below).
#
# Defines the imported target `onnxruntime` and ONNXRUNTIME_DLL (to copy next
# to executables), and stages its LICENSE and ThirdPartyNotices in
# <build>/onnxruntime-licenses for package.sh.
#
# The model: PaddleOCR's PP-LCNet_x1_0_doc_ori (Apache-2.0), a 4-way document
# orientation classifier (0/90/180/270), in ONNX from PaddlePaddle on Hugging
# Face, pinned to a revision and checked. It's built into the app as a Qt
# resource (:/models/doc_ori.onnx); see src/LabelOrientation.h.

set(ONNXRUNTIME_VERSION "1.32.0")
set(ONNXRUNTIME_SHA256 "aaa1d04fcf86bd31e84b90bc0cbde80e632bd0720dcc5d8ba05c4fe45c09d127")

set(DOC_ORI_REVISION "7330ab7039123e46af2dc03154b9969aa412c61d")
set(DOC_ORI_SHA256 "af9a0a4f317ff0709ce752067807f819cb15d883f8ecad89f28df1c6ee2d9c92")

include(FetchContent)
FetchContent_Declare(onnxruntime
    URL "https://github.com/microsoft/onnxruntime/releases/download/v${ONNXRUNTIME_VERSION}/onnxruntime-win-x64-${ONNXRUNTIME_VERSION}.zip"
    URL_HASH "SHA256=${ONNXRUNTIME_SHA256}"
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
FetchContent_MakeAvailable(onnxruntime)
set(_ort_root "${onnxruntime_SOURCE_DIR}")
foreach(_f lib/onnxruntime.dll lib/onnxruntime.lib include/onnxruntime_cxx_api.h LICENSE ThirdPartyNotices.txt)
    if(NOT EXISTS "${_ort_root}/${_f}")
        message(FATAL_ERROR "onnxruntime: ${_ort_root} has no ${_f}")
    endif()
endforeach()

add_library(onnxruntime SHARED IMPORTED)
set_target_properties(onnxruntime PROPERTIES
    IMPORTED_IMPLIB "${_ort_root}/lib/onnxruntime.lib"
    IMPORTED_LOCATION "${_ort_root}/lib/onnxruntime.dll"
    INTERFACE_INCLUDE_DIRECTORIES "${_ort_root}/include")
set(ONNXRUNTIME_DLL "${_ort_root}/lib/onnxruntime.dll")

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
