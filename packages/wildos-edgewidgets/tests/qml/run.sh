#!/bin/sh
# Runs the QML tests off screen against the real edge stacks and edit mode,
# on stand-ins (mocks/) for the C++ types and the widgets they show. Needs
# qmltestrunner and wildos-ui; further arguments go to qmltestrunner, such as
# -import <dir>.
set -e
here=$(cd "$(dirname "$0")" && pwd)
module=$(mktemp -d)/org/wildos/edgewidgets
mkdir -p "$module/core" "$module/widgets"
cp "$here"/../../qml/core/*.qml "$here"/mocks/*.qml "$module/core/"
cp "$here"/mocks/widgets/* "$module/widgets/"
{
    echo "module org.wildos.edgewidgets"
    for file in "$module"/core/*.qml; do
        type=$(basename "$file" .qml)
        if grep -q '^pragma Singleton' "$file"; then
            echo "singleton $type 1.0 core/$type.qml"
        else
            echo "$type 1.0 core/$type.qml"
        fi
    done
} > "$module/qmldir"
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
exec "${QMLTESTRUNNER:-qmltestrunner}" -import "${module%/org/wildos/edgewidgets}" -input "$here" "$@"
