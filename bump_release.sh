#!/usr/bin/env bash
#
# This script bump scrcpy release by editing all the necessary files.
#
# Usage:
#
#     ./bump_release.sh 3.0 SHA256SUMS.txt
#
# Then check the diff manually to confirm that everything is ok.

set -e

if [[ $# != 2 ]]
then
    echo "Syntax: $0 <version> <SHA256SUMS.txt>" >&2
    exit 1
fi

VERSION="$1"
SHASUMS="$2"

SCRCPY_SERVER_SUM=$(< "$SHASUMS" grep scrcpy-server- | cut -c-64)
SCRCPY_LINUX_X86_64_SUM=$(< "$SHASUMS" grep scrcpy-linux-x86_64- | cut -c-64)
SCRCPY_WIN32_SUM=$(< "$SHASUMS" grep scrcpy-win32- | cut -c-64)
SCRCPY_WIN64_SUM=$(< "$SHASUMS" grep scrcpy-win64- | cut -c-64)
SCRCPY_MACOS_X86_64_SUM=$(< "$SHASUMS" grep scrcpy-macos-x86_64- | cut -c-64)
SCRCPY_MACOS_AARCH64_SUM=$(< "$SHASUMS" grep scrcpy-macos-aarch64- | cut -c-64)

sed -i "s/# scrcpy (v[0-9\.]\+)/# scrcpy (v$VERSION)/" README.md

update_release() {
    local FILENAME="$1"
    local SHA256SUM="$2"
    local FILE="$3"

    sed -i -E -e "/\[\`$FILENAME-v.*\`\]\[.*\]/{
            N
            s/SHA-256: \`[a-f0-9]{64}\`/SHA-256: \`$SHA256SUM\`/
        }" "$FILE"
    sed -i "s/\[\`$FILENAME-v[0-9\.]*[0-9]\(.*\)\`\]/\[\`$FILENAME-v$VERSION\1\`\]/" "$FILE"
}

update_release scrcpy-server "$SCRCPY_SERVER_SUM" doc/build.md
update_release scrcpy-linux "$SCRCPY_LINUX_X86_64_SUM" doc/linux.md
update_release scrcpy-win32 "$SCRCPY_WIN32_SUM" doc/windows.md
update_release scrcpy-win64 "$SCRCPY_WIN64_SUM" doc/windows.md
update_release scrcpy-macos "$SCRCPY_MACOS_AARCH64_SUM" doc/macos.md


#sed -i -E -e "/\[\`scrcpy-server-v.*\`\]\[direct-scrcpy-server\]/{
#        N
#        s/SHA-256: \`[a-f0-9]{64}\`/SHA-256: \`$SCRCPY_SERVER_SUM\`/
#    }" doc/build.md
#sed -i "s/\[\`scrcpy-server-v[0-9\.]\+\`\]/\[\`scrcpy-server-v$VERSION\`\]/" doc/build.md

rename_links() {
    local FILE="$1"
    sed -i "s,\(https://github.com/Genymobile/scrcpy/releases/download/v\)[0-9\.]\+/\(scrcpy-.*-v\)[0-9\.]*[0-9]\(.*\),\1$VERSION/\2$VERSION\3," "$FILE"
}

rename_links doc/build.md
rename_links doc/linux.md
rename_links doc/windows.md
rename_links doc/macos.md

rename_links install_release.sh
sed -i "s/^\(PREBUILT_SERVER_SHA256=\).*/\1$SCRCPY_SERVER_SUM/" install_release.sh

echo done
