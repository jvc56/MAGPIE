#!/bin/bash
set -e

# Usage:
#   ./download_data.sh          downloads data/ and testdata/
#   ./download_data.sh --book   downloads the opening books into data/books/

# Versioned data configuration
DATA_VERSION="20260925"
TESTDATA_VERSION="20260101"

# The MAGPIE-DATA commit to download from: data fetch's DATA_FETCH_COMMIT, in
# src/impl/data_fetch.h, which CI checks it matches. MAGPIE-DATA rebuilds a
# data version in place, so a commit, unlike its main branch, always gives the
# data this MAGPIE was pinned to.
DATA_COMMIT="3b1623500183f37d7b2374a8532ea3c93ae915cf"

# GitHub repository details
REPO_OWNER="jvc56"
REPO_NAME="MAGPIE-DATA"

# Base URL for raw files
BASE_URL="https://github.com/${REPO_OWNER}/${REPO_NAME}/raw/${DATA_COMMIT}/versioned-tarballs"

# Base URL for release assets, such as the opening books
RELEASE_BASE_URL="${MAGPIE_RELEASE_BASE_URL:-https://github.com/${REPO_OWNER}/${REPO_NAME}/releases/download}"

# The opening books, each a gzipped .obk attached to a MAGPIE-DATA release:
# lexicon, release tag, sha256 of the .obk.gz, sha256 of the .obk.
OPENING_BOOKS=(
    "CSW24 book-CSW24-20261206 289b870c0ce57d461f2ce67287db8691a058b3f9608c70eb526f522b1ca5eb6d 009265ae35d60012bf4b49c956391112b1034dd9234d15044a8ee7cd8916f888"
)

# Base URL for release assets, such as the opening books
RELEASE_BASE_URL="${MAGPIE_RELEASE_BASE_URL:-https://github.com/${REPO_OWNER}/${REPO_NAME}/releases/download}"

# The opening books, each a gzipped .obk attached to a MAGPIE-DATA release:
# lexicon, release tag, sha256 of the .obk.gz, sha256 of the .obk.
OPENING_BOOKS=(
    "CSW24 book-CSW24-20261206 289b870c0ce57d461f2ce67287db8691a058b3f9608c70eb526f522b1ca5eb6d 009265ae35d60012bf4b49c956391112b1034dd9234d15044a8ee7cd8916f888"
)

# Get script directory (where MAGPIE is located)
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Function to download and extract a tarball (handles chunking automatically)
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

sha256_of() {
    if command -v sha256sum > /dev/null 2>&1; then
        sha256sum "$1" | cut -d' ' -f1
    else
        shasum -a 256 "$1" | cut -d' ' -f1
    fi
}

# Downloads each opening book to data/books/<LEX>.obk, checking its sha256,
# unless the book there already matches.
download_opening_books() {
    local books_dir="${SCRIPT_DIR}/data/books"
    mkdir -p "$books_dir"
    for entry in "${OPENING_BOOKS[@]}"; do
        local lexicon tag gz_sha256 book_sha256
        read -r lexicon tag gz_sha256 book_sha256 <<< "$entry"
        local book="${books_dir}/${lexicon}.obk"
        if [ -f "$book" ] && [ "$(sha256_of "$book")" = "$book_sha256" ]; then
            echo "The ${lexicon} opening book is up to date"
            continue
        fi
        local url="${RELEASE_BASE_URL}/${tag}/${lexicon}.obk.gz"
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
    done
}

case "${1:-}" in
    "")
        download_and_extract "data" "$DATA_VERSION"
        download_and_extract "testdata" "$TESTDATA_VERSION"

        echo "Data download complete!"
        echo "  Data version: ${DATA_VERSION}"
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
