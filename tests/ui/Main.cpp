#include <gtest/gtest.h>

#include <clocale>

#include <QApplication>

int main(int argc, char** argv)
{
    // Without a display, unless somebody wants to watch.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    ::testing::InitGoogleTest(&argc, argv);
    QApplication application(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    std::setlocale(LC_NUMERIC, "C"); // Qt takes over that of the system; numbers are written with a point here
    return RUN_ALL_TESTS();
}
