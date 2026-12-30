# SPDX-License-Identifier: LicenseRef-PARAS
include(../../configure/LIB.pri)
TARGET = ParasQtCore
INCLUDEPATH += . ../Widgets
QT += core widgets
DEFINES += PARASQT_LIBRARY
HEADERS += ../Widgets/ParasPhaseControlWidget.h ../Widgets/ParasDigitalControlWidget.h ../Widgets/ParasAnalogControlWidget.h ParasQtGlobal.h ParasPVManager.h ParasPVBinding.h ParasBranding.h \
    ../Widgets/ParasPVLabel.h ../Widgets/ParasPVLineEdit.h \
    ../Widgets/ParasMultiKeyWidget.h \
    ../Widgets/ParasAnalogSlider.h
SOURCES += ../Widgets/ParasPhaseControlWidget.cpp ../Widgets/ParasDigitalControlWidget.cpp ../Widgets/ParasAnalogControlWidget.cpp ParasPVManager.cpp ParasPVBinding.cpp ParasBranding.cpp \
    ../Widgets/ParasPVLabel.cpp ../Widgets/ParasPVLineEdit.cpp \
    ../Widgets/ParasMultiKeyWidget.cpp \
    ../Widgets/ParasAnalogSlider.cpp

# PARAS icon and badge, applied to every ParasQt application (ParasBranding.h)
RESOURCES += parasqt_branding.qrc

# Where the licence dialog looks for paras-thirdparty (third-party notices,
# Qt's LGPL) besides $PARAS_THIRDPARTY and notices/ next to the program.
PARAS_THIRDPARTY_DIR = $$(PARAS_THIRDPARTY)
DEFINES += PARASQT_THIRDPARTY_DIR=\\\"$$PARAS_THIRDPARTY_DIR\\\"
