// Decodes synthetic frames with the bridge's own web page and writes what it made of them, for
// AprsGoldenTest. Usage: node tools/make_golden.mjs > app/src/test/resources/golden_frames.json
import { readFileSync } from "node:fs";
const page = readFileSync(process.argv[2] ?? new URL("../../hardware/xiao-kiss/main/index.html", import.meta.url), "utf8");
const from = page.indexOf("const hex2b"), to = page.indexOf("const SYM=");
if (from < 0 || to < from) throw new Error("the page's decoder has moved");
const { ax25, aprs, tnc2, hex2b } = new Function(page.slice(from, to) + "return {ax25,aprs,tnc2,hex2b};")();

let seed = 5100;
const rnd = n => (seed = (seed * 1103515245 + 12345) % 2147483648) % n;
const pick = s => s[rnd(s.length)];
const digits = n => Array.from({ length: n }, () => rnd(10)).join("");
const text = n => Array.from({ length: rnd(n) }, () => String.fromCharCode(32 + rnd(95))).join("");

const address = (call, last, repeated) => {
  const [name, ssid = 0] = call.split("-");
  return [...name.padEnd(6)].map(c => c.charCodeAt(0) << 1).concat((ssid << 1) | 0x60 | (repeated ? 0x80 : 0) | (last ? 1 : 0));
};
function frame(src, dst, path, info) {
  const calls = [dst, src, ...path], b = [];
  calls.forEach((c, i) => b.push(...address(c.replace("*", ""), i === calls.length - 1, c.endsWith("*"))));
  return b.concat(3, 0xf0, [...info].map(c => c.charCodeAt(0) & 255)).map(x => x.toString(16).padStart(2, "0")).join("");
}
const plain = () => `${digits(2)}${pick("0123456 ")}${pick("0123456789 ")}.${digits(1)}${pick("0123456789 ")}${pick("NS")}${pick("/\\A")}` +
  `${digits(3)}${digits(2)}.${digits(2)}${pick("EW")}${pick(">k-_[")}`;
const b91 = n => Array.from({ length: n }, () => String.fromCharCode(33 + rnd(91))).join("");
const packed = () => `${pick("/\\AZaj")}${b91(8)}${pick(">k-")}${b91(3)}`;
const place = () => (rnd(2) ? plain() : packed());
const kinds = [
  () => pick("!=") + place() + text(30),
  () => pick("/@") + digits(6) + pick("zh/") + place() + text(30),
  () => ";" + text(10).padEnd(9).slice(0, 9) + pick("*_") + digits(6) + "z" + place() + text(20),
  () => ")" + "ITEM" + digits(rnd(5)) + pick("!_") + place() + text(20),
  () => ":" + "NI7O-9".padEnd(9) + ":" + text(40),
  () => ">" + text(40), () => "_" + digits(8) + "c220s004g005t077", () => "T#" + digits(3) + ",1,2,3",
  () => "}" + `KK7ABC-${rnd(16)}>APRS,TCPIP,NI7O-1*:` + pick("!=>") + place() + text(20),
  () => text(60), () => "", () => ")AB!", () => "}broken", () => "!" + "4903.5", () => "=/" + b91(4),
];
const path = () => [[], ["WIDE1-1"], ["WIDE1-1", "WIDE2-1"], ["N7ABC-3*", "WIDE2-1"], ["N7ABC*", "K7XYZ-10*"]][rnd(5)];
const frames = [
  frame("K7WX-1", "APRS", ["W7ACC-10*"], "!4530.00N/12030.00W_220/012g021t048r012p120h87b10082"),
  frame("W7TEST-2", "APRS", [], "_10090556c220s004g005t-03r000h00b09900"),
  frame("W7TEST-2", "APRS", [], "_10090556c220s004t000"),
  frame("W7TEST-2", "APRS", [], "_10090556c220s004t0"),
  // From the APRS specification and the bridge's ship format
  frame("NI7O-9", "APRS", ["WIDE1-1"], "!4903.50N/07201.75W>Test 001234"),
  frame("NI7O", "APRS", [], "=/5L!!<*e7>{?!Compressed"),
  frame("AIS", "APRS", ["NOGATE"], ")477553000!4734.97N/12220.75Ws051/000Ship moored"),
];
for (let i = 0; i < 300; i++) frames.push(frame(`N${digits(1)}TST-${rnd(16)}`, pick(["APRS", "AP5100", "APRS-3"]), path(), kinds[i % kinds.length]()));
for (let i = 0; i < 100; i++) {
  const dst = Array.from({ length: 6 }, () => pick("0123456789ABCDEFGHIJKLPQRSTUVWXYZ")).join("");
  const info = pick("`'") + Array.from({ length: 6 + rnd(3) }, () => String.fromCharCode(28 + rnd(100))).join("") + pick(">k[") + pick("/\\") + text(20);
  frames.push(frame("K7MIC-9", dst, path(), info));
}
console.log(JSON.stringify(frames.map(hex => {
  const f = ax25(hex2b(hex)), a = aprs(f);
  return { hex, tnc2: tnc2(f), name: a.name, kind: a.kind, via: a.via, comment: a.comment, pos: a.pos && { ...a.pos, rest: undefined } };
}), null, 0).replaceAll('},{"hex"', '},\n{"hex"'));
