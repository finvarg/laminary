const dgram = require("node:dgram");
const { performance } = require("node:perf_hooks");
const { randomInt } = require("node:crypto");

const host = process.argv[2] || "192.168.1.77";
const rate = 192000;
const bits = Number(process.argv[3] || 32);
const duration = Number(process.argv[4] || 5);
const numbered = process.argv[5] === "--numbered";
if ((bits !== 24 && bits !== 32) || !Number.isInteger(duration) ||
    duration < 1 || duration > 45 || (numbered && bits !== 32) ||
    (process.argv[5] && !numbered)) {
  console.error("Usage: node scream-probe.js [IPv4] [24|32] [seconds:1..45] [--numbered]");
  process.exit(2);
}
const framesPerPacket = 1152 / (2 * bits / 8);
const packetCount = Math.ceil(rate * duration / framesPerPacket);
const packet = Buffer.alloc(1157);
packet.set([4, bits, 2, 3, numbered ? 0x40 : 0]);
const run = numbered ? randomInt(1, 65536) : 0;
if (numbered) {
  packet.writeUInt16LE(0x4d4c, 5);
  packet.writeUInt16LE(run, 13);
  packet.writeUInt16LE(packetCount, 17);
}

const socket = dgram.createSocket("udp4");
let queued = 0;
let completed = 0;

socket.once("error", (error) => {
  console.error(error.message);
  process.exitCode = 1;
  socket.close();
});

socket.bind(0, () => {
  console.log(`Sending ${packetCount} UDP packets (192000 Hz / ${bits} bit) to ${host}:4011`);
  if (numbered) console.log(`Run ID: ${run}; expected sequences: 0 through ${packetCount - 1}`);
  const start = performance.now();
  let previousSend = start;
  let maxSendGap = 0;
  let maxBatch = 0;

  function sendDue() {
    const elapsed = performance.now() - start;
    const due = Math.min(packetCount, Math.floor(elapsed * rate / 1000 / framesPerPacket) + 1);
    maxBatch = Math.max(maxBatch, due - queued);
    while (queued < due) {
      const now = performance.now();
      maxSendGap = Math.max(maxSendGap, now - previousSend);
      previousSend = now;
      const payload = numbered ? Buffer.from(packet) : packet;
      if (numbered) payload.writeUInt16LE(queued, 9);
      socket.send(payload, 4011, host, (error) => {
        if (error) {
          if (!process.exitCode) console.error(error.message);
          process.exitCode = 1;
        }
        completed++;
        if (completed === packetCount) {
          console.log(`UDP callbacks: ${completed}; elapsed: ${Math.round(performance.now() - start)} ms`);
          console.log(`Max send gap: ${maxSendGap.toFixed(2)} ms; max batch: ${maxBatch} packets`);
          socket.close();
        }
      });
      queued++;
    }
    if (queued < packetCount) setImmediate(sendDue);
  }

  sendDue();
});