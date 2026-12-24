#include "app/OmakadeApp.h"

#include <QtQml/qqmlextensionplugin.h>

// The QML module is a static plugin of omakade_app.
Q_IMPORT_QML_PLUGIN(WildOS_GamesPlugin)

int main(int argc, char* argv[]) {
  return runOmakade(argc, argv, nullptr);
}
