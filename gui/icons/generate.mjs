// Run with Node and librsvg. Only needed to change the artwork.
// All paths share a 128-unit grid. No text rendering or installed fonts.
import { execFileSync } from "node:child_process";
import { mkdirSync, writeFileSync } from "node:fs";
import { fileURLToPath } from "node:url";

process.chdir(fileURLToPath(new URL(".", import.meta.url)));

const letter = "M23 91V29H39L54 55L69 29H85V91H70V55L55 80H53L38 55V91Z";
const score = "M91 82C93 78 96 77 100 77C109 77 112 85 106 88C113 91 110 101 100 101Q93 101 90 96L95 93C98 98 105 97 105 93C105 91 103 90 100 90H98V86H100C106 86 106 81.5 100 81.5Q97 81.5 95 84.5Z";
const rim = 6;

function svg(content, size = 128, viewBox = "0 0 128 128") {
    return `<svg xmlns="http://www.w3.org/2000/svg" width="${size}" height="${size}" viewBox="${viewBox}">
${content}
</svg>\n`;
}

function mark(size, rounded) {
    // At taskbar sizes give the score more space and keep its counters open.
    if (size <= 20) {
        return '<path fill="white" d="M24 88V32H36L48 54L60 32H72V88H60V58L48 78L36 58V88ZM80 64H104V104H80V96H96V88H84V80H96V72H80Z"/>';
    }
    const strokes = rounded ? ' stroke="white" stroke-width="2" stroke-linejoin="round"' : "";
    const position = size <= 32 ? ' transform="translate(4 4) scale(.9 .95)"' : "";
    const number = size <= 32 ? ' transform="translate(-16 -16) scale(1.11 1.16)"' : "";
    return `<path fill="white" d="${letter}"${strokes}${position}/>
<path fill="white" d="${score}"${number}/>`;
}

function gradient(id, start, end, slope = 0) {
    return `<linearGradient id="${id}" x2="${slope}" y2="1">
  <stop stop-color="${start}"/><stop offset="1" stop-color="${end}"/>
</linearGradient>`;
}

// Both edges of the rim use concentric corners. Snap the border to a
// whole pixel at small sizes so it survives on light and dark desktops.
function tile(platform, size) {
    const windows = platform === "windows";
    const small = size <= 32;
    const profile = !windows && !small;
    const edge = profile ? 12 : 8;
    const width = 128 - edge * 2;
    const radius = small ? 15 : windows ? 14 : 17;
    const border = small ? Math.round(rim * size / 128) * 128 / size : rim;
    const rect = (inset, fill, top = 0) => {
        const length = width - 2 * inset;
        return `<rect x="${edge + inset}" y="${edge + inset + top}" width="${length}" height="${length}" rx="${radius - inset}" fill="${fill}"/>`;
    };
    const blue = windows ? gradient("blue", "#37baff", "#095cf6", .58) :
        gradient("blue", "#349fff", "#146beb");
    const face = windows ? gradient("face", "#222831", "#04060a", .58) :
        gradient("face", "#191d23", "#0b0d11");
    const layers = [`<defs>\n${blue}\n${face}\n</defs>`];
    if (profile) layers.push(rect(0, "#093d98", 4));
    layers.push(rect(0, "url(#blue)"), rect(border, "url(#face)"));
    const scale = profile ? .86 : .92;
    const offset = profile ? "7 9" : "4 5";
    const letters = mark(size, windows && !small);
    layers.push(small ? letters :
        `<g transform="translate(${offset}) scale(${scale})">\n${letters}\n</g>`);
    return svg(layers.join("\n"));
}

// The system masks the blue base. The inset black face follows the
// continuous curvature of the macOS mask, with the lettering above it.
const assets = "MAGPIE.icon/Assets";
mkdirSync(assets, { recursive: true });
const face = 'M47 14H81C93 14 99 14 104.5 18Q114 24.5 114 42V86Q114 103.5 104.5 110C99 114 93 114 81 114H47C35 114 29 114 23.5 110Q14 103.5 14 86V42Q14 24.5 23.5 18C29 14 35 14 47 14Z';
writeFileSync(assets + "/Ink.svg", svg(`<path fill="#0b0d12" d="${face}"/>`, 1024, "8 8 112 112"));
writeFileSync(assets + "/Score.svg", svg(`<g transform="translate(4 5) scale(.92)">\n${mark(1024, true)}\n</g>`, 1024, "8 8 112 112"));

function raster(platform, size) {
    return execFileSync("rsvg-convert", ["-w", String(size)], { input: tile(platform, size) });
}

// hicolor scalable artwork and the GTK window bitmap.
writeFileSync("magpiedx.svg", tile("linux", 128));
writeFileSync("../assets/icon.png", raster("linux", 512));
for (const size of [16, 24, 32]) {
    writeFileSync(`linux-${size}.png`, raster("linux", size));
}

// ICO allows a PNG per size. The directory uses zero for 256 pixels.
const sizes = [16, 20, 24, 32, 40, 48, 64, 80, 96, 128, 256];
const directory = Buffer.alloc(6 + 16 * sizes.length);
directory.writeUInt16LE(1, 2); // ICONDIR type
directory.writeUInt16LE(sizes.length, 4);
let offset = directory.length;
const frames = sizes.map((size, index) => {
    const png = raster("windows", size);
    const entry = directory.subarray(6 + 16 * index);
    entry[0] = entry[1] = size % 256;
    entry.writeUInt16LE(1, 4); // planes
    entry.writeUInt16LE(32, 6); // RGBA
    entry.writeUInt32LE(png.length, 8);
    entry.writeUInt32LE(offset, 12);
    offset += png.length;
    return png;
});
writeFileSync("../../windows/magpiedx.ico", Buffer.concat([directory, ...frames]));
