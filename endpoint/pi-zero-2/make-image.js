const fs=require('fs'),path=require('path');
const src=process.argv[2],dest=process.argv[3];
const S=512,start=2048,total=131072,reserved=32;
let fatS=1;while(fatS*128<Math.floor(total-reserved-2*fatS)+2)fatS++;
const first=start+reserved+2*fatS,clusters=total-reserved-2*fatS;
const b=Buffer.alloc((start+total)*S);
const u16=(o,x)=>b.writeUInt16LE(x,o),u32=(o,x)=>b.writeUInt32LE(x,o);
b[446]=0x80;b[447]=0x20;b[448]=0x21;b[449]=0;b[450]=0x0c;b[451]=0xfe;b[452]=0xff;b[453]=0xff;u32(454,start);u32(458,total);u16(510,0xaa55);
// These two alternating records are outside the FAT32 boot partition.
const ipMarker = 'LAMINARY-NET-IP1';
b.write(ipMarker, 384, 'ascii');
for (const sector of [64, 65]) {
 const offset = sector * S;
 b.write(ipMarker, offset, 'ascii');
 let crc = 0xffffffff;
 for (let i = offset; i < offset + S - 4; i++) {
  crc ^= b[i];
  for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
 }
 u32(offset + S - 4, (~crc) >>> 0);
}
let o=start*S;b.set([0xeb,0x58,0x90],o);b.write('MSWIN4.1',o+3,'ascii');u16(o+11,S);b[o+13]=1;u16(o+14,reserved);b[o+16]=2;b[o+21]=0xf8;u16(o+24,63);u16(o+26,255);u32(o+28,start);u32(o+32,total);u32(o+36,fatS);u32(o+44,2);u16(o+48,1);u16(o+50,6);b[o+64]=0x80;b[o+66]=0x29;u32(o+67,0x41554431);b.write('AUDIO001   ',o+71,'ascii');b.write('FAT32   ',o+82,'ascii');u16(o+510,0xaa55);b.copy(b,(start+6)*S,o,o+S);
const fat=Buffer.alloc(fatS*S);fat.writeUInt32LE(0x0ffffff8,0);fat.writeUInt32LE(0x0fffffff,4);fat.writeUInt32LE(0x0fffffff,8);
let next=3,dir=first*S,slot=0;
const checksum=name=>{let x=0;for(const c of name)x=(((x&1)?128:0)+(x>>1)+c)&255;return x};
function entry(e){if(slot>=16)throw Error('root directory capacity exceeded');e.copy(b,dir+32*slot++);}
function add(name,data,index){
 let short=name.toUpperCase().split('.');let isShort=short.length===2&&short[0].length<=8&&short[1].length<=3;
 let alias=Buffer.from(isShort?short[0].padEnd(8)+short[1].padEnd(3):('FILE'+String(index).padStart(4,'0')+'DTB'),'ascii');
 if(!isShort){let chars=Array.from(name).map(c=>c.charCodeAt(0));chars.push(0);while(chars.length%13)chars.push(0xffff);const num=chars.length/13;for(let i=num;i>=1;i--){let e=Buffer.alloc(32,0xff);e[0]=i|(i===num?0x40:0);e[11]=0x0f;e[12]=0;e[13]=checksum(alias);e.writeUInt16LE(0,26);let pos=[1,3,5,7,9,14,16,18,20,22,24,28,30];for(let j=0;j<13;j++)e.writeUInt16LE(chars[(i-1)*13+j],pos[j]);entry(e);}}
 const count=Math.ceil(data.length/S),base=next;for(let i=0;i<count;i++){fat.writeUInt32LE(i===count-1?0x0fffffff:next+1,next*4);next++;}
 data.copy(b,(first+base-2)*S);let e=Buffer.alloc(32);alias.copy(e);e[11]=0x20;e.writeUInt16LE(base>>>16,20);e.writeUInt16LE(base&65535,26);e.writeUInt32LE(data.length,28);entry(e);
}
const files=fs.readdirSync(src);files.forEach((f,i)=>add(f,fs.readFileSync(path.join(src,f)),i));
for(let sector of [1,7]){let p=(start+sector)*S;u32(p,0x41615252);u32(p+484,0x61417272);u32(p+488,clusters-(next-2));u32(p+492,next);u32(p+508,0xaa550000);}
fat.copy(b,(start+reserved)*S);fat.copy(b,(start+reserved+fatS)*S);fs.writeFileSync(dest,b);console.log('FAT32 clusters',clusters,'image bytes',b.length,'files',files.length);
