#!/bin/bash
# SPDX-License-Identifier: LicenseRef-PARAS
# Two SYS-9100 supplies as one steerer pair: X on port PSX, Y on PSY.
T=$(dirname "$0")/db/sys9100_paras.db
sed 's/\$(USER)/MAG01:X/g; s/\$(HWUNIT)/PSX/g; s/\$(GROUP)/MAG01:XY/g; s/\$(AXIS)/x/g; s/\$(ORDER)/0/g' $T
sed 's/\$(USER)/MAG01:Y/g; s/\$(HWUNIT)/PSY/g; s/\$(GROUP)/MAG01:XY/g; s/\$(AXIS)/y/g; s/\$(ORDER)/1/g' $T
