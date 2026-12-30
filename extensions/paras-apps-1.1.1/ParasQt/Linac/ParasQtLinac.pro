# SPDX-License-Identifier: LicenseRef-PARAS
# ParasQtLinac: the LINAC control widgets (from LINAC_RFCONTROL) on the PARAS
# native client. QEFramework is no longer used:
#   QEString        -> PvMonitor on ParasPVManager
#   QEAnalogSlider  -> ParasAnalogSlider (ParasQtCore)
#   QECheckBox      -> direct writes through ParasPVManager
include(../../configure/LIB.pri)
TARGET = ParasQtLinac
INCLUDEPATH += . ../Core ../Widgets
QT += core gui widgets


SOURCES += \
    AnalogControl/analogcontrolconstants.cpp \
    AnalogControl/analogcontrolpanel.cpp \
    AnalogControl/analogcontrolwidget.cpp \
    AnalogControl/analogcontrolwindow.cpp \
    AnalogControl/continousbuttonsgroupbox.cpp \
    AnalogControl/precisecontrol.cpp \
    AnalogControl/rateselector.cpp \
    ConfigFileProcessing/configfileprocessing.cpp \
    ConfigFileProcessing/configfileprocessingtest.cpp \
    DigitalInWidget/digitalinwidget.cpp \
    DigitalOut/digitalout.cpp \
    DigitalOut/digitaloutbutton.cpp \
    DigitalOut/digitalouttest.cpp \
    DigitalOut/doutbuttondetails.cpp \
    DigitalOut/doutbuttondialog.cpp \
    DigitalOut/doutbuttonfactory.cpp \
    Lts/ltseditor.cpp \
    Meter/metergauge.cpp \
    Meter/meterpanel.cpp \
    Meter/meterwindow.cpp \
    SelectionBar/selectionbar.cpp \
    SelectionBar/selectiondialog.cpp \
    SettingFileReader/settingsfilereader.cpp \
    Table/generalpurposetable.cpp \
    Table/tableinterface.cpp \
    Table/tablewidget.cpp \
    Vacuum/vacuumgraph.cpp \
    analogcontrol.cpp \
    analogparameterviewer.cpp \
    analogprocessvalueviewer.cpp \
    globalconstants.cpp \
    linacpaths.cpp \
    pvmonitor.cpp \
    pvmonitorfactory.cpp \
    settingsandconstants.cpp

HEADERS += \
    AnalogControl/analogcontrolconstants.h \
    AnalogControl/analogcontrolpanel.h \
    AnalogControl/analogcontrolwidget.h \
    AnalogControl/analogcontrolwindow.h \
    AnalogControl/continousbuttonsgroupbox.h \
    AnalogControl/precisecontrol.h \
    AnalogControl/rateselector.h \
    ConfigFileProcessing/configfileprocessing.h \
    ConfigFileProcessing/configfileprocessingtest.h \
    DigitalInWidget/digitalinwidget.h \
    DigitalOut/digitalout.h \
    DigitalOut/digitaloutbutton.h \
    DigitalOut/digitalouttest.h \
    DigitalOut/doutbuttondetails.h \
    DigitalOut/doutbuttondialog.h \
    DigitalOut/doutbuttonfactory.h \
    Lts/ltseditor.h \
    Meter/metergauge.h \
    Meter/meterpanel.h \
    Meter/meterwindow.h \
    SelectionBar/selectionbar.h \
    SelectionBar/selectiondialog.h \
    SettingFileReader/settingsfilereader.h \
    Table/generalpurposetable.h \
    Table/tableinterface.h \
    Table/tablewidget.h \
    Vacuum/vacuumgraph.h \
    analogcontrol.h \
    analogparameterviewer.h \
    analogprocessvalueviewer.h \
    globalconstants.h \
    linacpaths.h \
    pvmonitor.h \
    pvmonitorfactory.h \
    settingsandconstants.h

FORMS += DigitalOut/doutbuttondialog.ui
