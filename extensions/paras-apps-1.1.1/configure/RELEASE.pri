# SPDX-License-Identifier: LicenseRef-PARAS
# Where the packages these Apps build against are, as a TOP's configure/RELEASE.
#
# PARAS: a PARAS source tree built with "make OS=LINUX", or an installed PARAS
# base; either has include/paras and lib/LINUX/libparas-client.a. At least
# the version in configure/CONFIG.pri (PARAS_MIN_VERSION).
# Also: qmake PARAS=/path ..., or the PARAS environment variable. Settings for
# one machine only go in configure/RELEASE.local.pri (same syntax).
PARAS = /opt/paras

# paras-archiver, for MasarViewer only (it is left out of the build when
# $PARAS_ARCHIVER/lib/LINUX/libParasArchiveClient.a is not there).
# PARAS_ARCHIVER = /path/to/paras-archiver
