# SPDX-License-Identifier: LicenseRef-PARAS
# Sourced by the scripts here: the paras-thirdparty folder this file is in,
# its vendor boot files and its downloads.
PARAS_THIRDPARTY=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
export PARAS_THIRDPARTY
TP_VENDOR=$PARAS_THIRDPARTY/zynqmp/vendor
TP_SRC=$PARAS_THIRDPARTY/src
