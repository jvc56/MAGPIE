#!/bin/bash
set -e

# Usage:
#   ./download_data.sh          downloads data/ and testdata/
#   ./download_data.sh --book   downloads the opening books into data/books/
#
# MAGPIE_DATA_RELEASE=latest ./download_data.sh takes the latest data release
# in place of the one data-release.txt names.

# The data comes from a MAGPIE-DATA release, data-YYYYMMDD: the one
# data-release.txt names, which development and CI stay on, or with
# MAGPIE_DATA_RELEASE=latest the latest (MAGPIE_DATA_RELEASE=<tag> names
# another). Its manifest.json gives the tarball's SHA-256, and each lexicon's
# opening book.
TESTDATA_VERSION="20260101"

# The MAGPIE-DATA commit the test data comes from, which a commit pins.
TESTDATA_COMMIT="ecf85bfb6a16f47a26c4d3a87144242107cb0cf5"

# GitHub repository details
REPO_OWNER="jvc56"
REPO_NAME="MAGPIE-DATA"

# Base URL for raw files
BASE_URL="https://github.com/${REPO_OWNER}/${REPO_NAME}/raw/${TESTDATA_COMMIT}/versioned-tarballs"

# Base URL for release assets
RELEASES_URL="${MAGPIE_RELEASES_URL:-https://github.com/${REPO_OWNER}/${REPO_NAME}/releases}"

# Get script directory (where MAGPIE is located)
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Downloads the test data's tarball (handles chunking automatically)
download_and_extract() {
    local name=$1
    local version=$2
    local tarball_base="${BASE_URL}/${name}-${version}.tgz"

    echo "Downloading MAGPIE ${name} version ${version}..."

    # Check if tarball is chunked by trying to download the first chunk
    if curl -sfI "${tarball_base}.aa" > /dev/null 2>&1; then
        echo "Downloading chunked ${name} tarball..."
        local temp_dir=$(mktemp -d)
        local chunk_suffix="aa"
        local chunk_num=0

        while curl -sfL "${tarball_base}.${chunk_suffix}" -o "${temp_dir}/${name}.tgz.${chunk_suffix}"; do
            echo "  Downloaded chunk ${chunk_suffix}"
            chunk_num=$((chunk_num + 1))

            # Increment two-letter suffix (aa -> ab -> ac -> ... -> az -> ba -> bb -> ...)
            local second_char=$(echo "$chunk_suffix" | cut -c2)
            if [ "$second_char" = "z" ]; then
                local first_char=$(echo "$chunk_suffix" | cut -c1 | tr 'a-y' 'b-z')
                chunk_suffix="${first_char}a"
            else
                local first_char=$(echo "$chunk_suffix" | cut -c1)
                second_char=$(echo "$second_char" | tr 'a-y' 'b-z')
                chunk_suffix="${first_char}${second_char}"
            fi

            # Safety limit
            if [ $chunk_num -gt 26 ]; then
                echo "Error: Too many chunks, something went wrong"
                rm -rf "$temp_dir"
                exit 1
            fi
        done

        # Reassemble and extract
        cat "${temp_dir}"/${name}.tgz.* | tar -xzf - -C "$SCRIPT_DIR"
        rm -rf "$temp_dir"
    else
        echo "Downloading single ${name} tarball..."
        curl -sfL "${tarball_base}" | tar -xzf - -C "$SCRIPT_DIR"
    fi
}

# The release to download: MAGPIE_DATA_RELEASE, else data-release.txt's.
data_release() {
    if [ -n "${MAGPIE_DATA_RELEASE:-}" ]; then
        echo "$MAGPIE_DATA_RELEASE"
    else
        tr -d '[:space:]' < "${SCRIPT_DIR}/data-release.txt"
    fi
}

# Downloads the release's manifest.json to $1.
download_manifest() {
    local release
    release=$(data_release)
    local url
    if [ "$release" = "latest" ]; then
        url="${RELEASES_URL}/latest/download/manifest.json"
    else
        url="${RELEASES_URL}/download/${release}/manifest.json"
    fi
    if ! curl -fsSL "$url" -o "$1"; then
        echo "Error: could not download ${url}"
        exit 1
    fi
}

# Prints the manifest field $2 (a Python expression on `manifest`) of $1.
manifest_field() {
    python3 -c 'import json, sys
manifest = json.load(open(sys.argv[1]))
print(eval(sys.argv[2]))' "$1" "$2"
}

# Downloads the release's tarball, checks it against the manifest, and
# unpacks it into data/.
download_data() {
    local temp_dir
    temp_dir=$(mktemp -d)
    local manifest="${temp_dir}/manifest.json"
    download_manifest "$manifest"
    local tag base source sha256
    tag=$(manifest_field "$manifest" 'manifest["tag"]')
    base=$(manifest_field "$manifest" 'manifest["baseUrl"]')
    source=$(manifest_field "$manifest" 'manifest["tarball"]["source"]')
    sha256=$(manifest_field "$manifest" 'manifest["tarball"]["sha256"]')
    echo "Downloading MAGPIE data ${tag}..."
    curl -fL --progress-bar "${base}/${source}" -o "${temp_dir}/${source}"
    if [ "$(sha256_of "${temp_dir}/${source}")" != "$sha256" ]; then
        rm -rf "$temp_dir"
        echo "Error: ${base}/${source} does not have the SHA-256 its manifest gives"
        exit 1
    fi
    tar -xzf "${temp_dir}/${source}" -C "$SCRIPT_DIR"
    rm -rf "$temp_dir"
    DATA_TAG="$tag"
}

sha256_of() {
    if command -v sha256sum > /dev/null 2>&1; then
        sha256sum "$1" | cut -d' ' -f1
    else
        shasum -a 256 "$1" | cut -d' ' -f1
    fi
}

# Downloads the share links' frozen files (MAGPIE-DATA's data/xs, which no
# data release holds) from TESTDATA_COMMIT to data/xs, each checked against
# data/xs/manifest.json. Its word graphs are links in MAGPIE-DATA: they are
# written here as the files they name, so a new data release's lexica can't
# change them.
download_share_link_data() {
    local raw="https://github.com/${REPO_OWNER}/${REPO_NAME}/raw/${TESTDATA_COMMIT}/data"
    local xs_dir="${SCRIPT_DIR}/data/xs"
    local temp_dir
    temp_dir=$(mktemp -d)
    echo "Downloading the share links' data..."
    if ! curl -fsSL "${raw}/xs/manifest.json" -o "${temp_dir}/manifest.json"; then
        rm -rf "$temp_dir"
        echo "Error: could not download ${raw}/xs/manifest.json"
        exit 1
    fi
    local files
    files=$(manifest_field "${temp_dir}/manifest.json" \
        '"\n".join(path + " " + entry["sha256"] for path, entry in manifest["files"].items())')
    local path sha256 source
    while read -r path sha256; do
        source="${raw}/xs/${path}"
        case "$path" in
            *.kwg) source="${raw}/lexica/$(basename "$path")" ;;
        esac
        mkdir -p "${temp_dir}/$(dirname "$path")"
        if ! curl -fsSL "$source" -o "${temp_dir}/${path}"; then
            rm -rf "$temp_dir"
            echo "Error: could not download ${source}"
            exit 1
        fi
        if [ "$(sha256_of "${temp_dir}/${path}")" != "$sha256" ]; then
            rm -rf "$temp_dir"
            echo "Error: ${source} does not have the SHA-256 data/xs/manifest.json gives"
            exit 1
        fi
    done <<< "$files"
    chmod 755 "$temp_dir"
    rm -rf "$xs_dir"
    mv "$temp_dir" "$xs_dir"
}

# Downloads each opening book the release's manifest lists to
# data/books/<LEX>.obk, checking its sha256, unless the book there already
# matches.
download_opening_books() {
    local books_dir="${SCRIPT_DIR}/data/books"
    mkdir -p "$books_dir"
    local manifest
    manifest=$(mktemp)
    download_manifest "$manifest"
    local books
    books=$(manifest_field "$manifest" '"\n".join(" ".join([lexicon["name"], lexicon["book"]["tag"], lexicon["book"]["source"], lexicon["book"]["gzSha256"], lexicon["book"]["sha256"]]) for lexicon in manifest["lexica"] if lexicon.get("book"))')
    rm -f "$manifest"
    while read -r lexicon tag source gz_sha256 book_sha256; do
        if [ -z "$lexicon" ]; then
            continue
        fi
        local book="${books_dir}/${lexicon}.obk"
        if [ -f "$book" ] && [ "$(sha256_of "$book")" = "$book_sha256" ]; then
            echo "The ${lexicon} opening book is up to date"
            continue
        fi
        local url="${RELEASES_URL}/download/${tag}/${source}"
        local download="${books_dir}/.${lexicon}.obk.gz.download"
        local partial="${books_dir}/.${lexicon}.obk.partial"
        echo "Downloading the ${lexicon} opening book (${tag})..."
        curl -fL --progress-bar "$url" -o "$download"
        if [ "$(sha256_of "$download")" != "$gz_sha256" ]; then
            rm -f "$download"
            echo "Error: ${url} does not have the expected sha256"
            exit 1
        fi
        gzip -dc "$download" > "$partial"
        rm -f "$download"
        if [ "$(sha256_of "$partial")" != "$book_sha256" ]; then
            rm -f "$partial"
            echo "Error: the ${lexicon} opening book does not have the expected sha256"
            exit 1
        fi
        mv "$partial" "$book"
        echo "  Wrote ${book}"
    done <<< "$books"
}

case "${1:-}" in
    "")
        download_data
        download_share_link_data
        download_and_extract "testdata" "$TESTDATA_VERSION"

        echo "Data download complete!"
        echo "  Data: ${DATA_TAG}"
        echo "  Testdata version: ${TESTDATA_VERSION}"
        ;;
    --book)
        download_opening_books
        echo "Opening book download complete!"
        ;;
    *)
        echo "Usage: $0 [--book]"
        exit 1
        ;;
esac
