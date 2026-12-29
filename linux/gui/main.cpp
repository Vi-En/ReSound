#include "main_window.hpp"
#include "resound/types.hpp"

#include <QApplication>
#include <cstring>
#include <iostream>

int main(int argc, char* argv[]) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--version") == 0 || std::strcmp(argv[i], "-v") == 0) {
            std::cout << "ReSound GUI " << resound::VERSION_STRING << "\n";
            return 0;
        }
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::cout << "Usage: resound-gui [--version | --help]\n"
                      << "LAN-only encrypted audio streaming for Linux.\n";
            return 0;
        }
    }

    QApplication app(argc, argv);
    app.setApplicationName("ReSound");
    app.setApplicationVersion(resound::VERSION_STRING);
    app.setOrganizationName("ReSound");

    MainWindow win;
    win.show();
    return app.exec();
}
