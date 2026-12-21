/* ir4vm.js - 32-bit IR4th Bytecode VM & Web Runtime */
(function (root, cliArgs) {
  "use strict";

  var OP_RET = 0;
  var OP_ENTER = 1;
  var OP_LEAVE = 2;
  var OP_PUSH_0_32 = 6;
  var OP_PUSH_I8 = 7;
  var OP_PUSH_W = 8;
  var OP_PUSH_I32 = 9;
  var OP_PUSH_F = 10;
  var OP_PUSH_DATA = 11;
  var OP_PUSH_FN = 12;
  var OP_INC = 13;
  var OP_DEC = 14;
  var OP_ADD_IMM8 = 15;
  var OP_STATIC_GET = 16;
  var OP_STATIC_GET32 = 17;
  var OP_STATIC_SET = 18;
  var OP_STATIC_SET32 = 19;
  var OP_LOCAL_GET = 20;
  var OP_LOCAL_GET32 = 21;
  var OP_LOCAL_SET = 22;
  var OP_LOCAL_SET32 = 23;
  var OP_LOCAL_ADDR = 24;
  var OP_DUP = 25;
  var OP_DUP32 = 26;
  var OP_DROP = 27;
  var OP_DROP32 = 28;
  var OP_SWAP = 29;
  var OP_SWAP_W32 = 30;
  var OP_SWAP_32W = 31;
  var OP_SWAP32 = 32;
  var OP_JMP = 33;
  var OP_JZ = 34;
  var OP_JTAB = 35;
  var OP_CALL = 36;
  var OP_ICALL = 37;
  var OP_CALL_EXTERN = 38;
  var OP_ADD = 39;
  var OP_SUB = 40;
  var OP_MUL = 41;
  var OP_DIV = 42;
  var OP_MOD = 43;
  var OP_UDIV = 44;
  var OP_UMOD = 45;
  var OP_AND = 46;
  var OP_OR = 47;
  var OP_XOR = 48;
  var OP_INVERT = 49;
  var OP_LSHIFT = 50;
  var OP_ARSHIFT = 51;
  var OP_RSHIFT = 52;
  var OP_FADD = 53;
  var OP_FSUB = 54;
  var OP_FMUL = 55;
  var OP_FDIV = 56;
  var OP_FNEG = 57;
  var OP_ADD32 = 58;
  var OP_SUB32 = 59;
  var OP_MUL32 = 60;
  var OP_DIV32 = 61;
  var OP_MOD32 = 62;
  var OP_UDIV32 = 63;
  var OP_UMOD32 = 64;
  var OP_AND32 = 65;
  var OP_OR32 = 66;
  var OP_XOR32 = 67;
  var OP_INV32 = 68;
  var OP_SHL32 = 69;
  var OP_ASHR32 = 70;
  var OP_RSHR32 = 71;
  var OP_EQ = 72;
  var OP_NE = 73;
  var OP_LT = 74;
  var OP_GT = 75;
  var OP_LE = 76;
  var OP_GE = 77;
  var OP_ULT = 78;
  var OP_UGT = 79;
  var OP_ULE = 80;
  var OP_UGE = 81;
  var OP_FEQ = 82;
  var OP_FNE = 83;
  var OP_FLT = 84;
  var OP_FGT = 85;
  var OP_EQ32 = 86;
  var OP_NE32 = 87;
  var OP_LT32 = 88;
  var OP_GT32 = 89;
  var OP_LE32 = 90;
  var OP_GE32 = 91;
  var OP_ULT32 = 92;
  var OP_UGT32 = 93;
  var OP_ULE32 = 94;
  var OP_UGE32 = 95;
  var OP_I8FETCH = 96;
  var OP_U8FETCH = 97;
  var OP_I8STORE = 98;
  var OP_FETCH = 99;
  var OP_STORE = 100;
  var OP_FETCH32 = 101;
  var OP_STORE32 = 102;
  var OP_BCOPY = 103;
  var OP_SEXT = 104;
  var OP_W2F = 105;
  var OP_F2W = 106;
  var OP_U16FETCH = 110;
  var OP_I16FETCH = 111;
  var OP_STORE16 = 112;
  var OP_DIVMOD = 113;
  var OP_UDIVMOD = 114;
  var OP_DIVMOD32 = 115;
  var OP_UDIVMOD32 = 116;

  function parseIr4Bin(bytes) {
    var dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    if (bytes.length < 28 ||
        bytes[0] !== 0x49 || bytes[1] !== 0x52 || bytes[2] !== 0x34 || bytes[3] !== 0x42) {
      throw new Error("Invalid IR4B binary");
    }
    var base = dv.getUint32(4, true);
    var entry = dv.getUint32(8, true);
    var codeSize = dv.getUint32(12, true);
    var initSize = dv.getUint32(16, true);
    var bssSize = dv.getUint32(20, true);
    var extCount = dv.getUint32(24, true);
    var pos = 28;
    var externs = [];
    for (var i = 0; i < extCount; i++) {
      var s = "";
      while (pos < bytes.length && bytes[pos] !== 0) {
        s += String.fromCharCode(bytes[pos++]);
      }
      pos++;
      externs.push(s);
    }
    var code = bytes.subarray(pos, pos + codeSize);
    pos += codeSize;
    var initData = bytes.subarray(pos, pos + initSize);
    return {
      base: base,
      entry: entry,
      codeSize: codeSize,
      initSize: initSize,
      bssSize: bssSize,
      flushTerm: function () {
        if (termDirty) flushTerm();
      },
      externs: externs,
      code: code,
      initData: initData
    };
  }

  function createIr4VM(binBytes, host, memSize) {
    var img = parseIr4Bin(binBytes);
    var totalMem = memSize || (1024 * 1024);
    var buf = new ArrayBuffer(totalMem);
    var mem = new Uint8Array(buf);
    var dv = new DataView(buf);

    mem.set(img.code, img.base);
    mem.set(img.initData, img.base + img.codeSize);

    var spTop = totalMem - 0x1000;
    var sp = spTop;
    var fp = totalMem - 0x20000;
    var pc = img.entry;
    var callStack = [0xFFFFFFFF];
    var halted = false;
    var exitCode = 0;
    var yieldRequested = false;

    var vm = {
      mem: mem,
      dv: dv,
      img: img,
      halted: false,
      exitCode: 0,
      popI32: function () {
        var v = dv.getInt32(sp, true);
        sp += 4;
        return v;
      },
      popU32: function () {
        var v = dv.getUint32(sp, true);
        sp += 4;
        return v;
      },
      pushI32: function (v) {
        sp -= 4;
        dv.setInt32(sp, v | 0, true);
      },
      pushU32: function (v) {
        sp -= 4;
        dv.setUint32(sp, v >>> 0, true);
      },
      readStr: function (addr) {
        var s = "";
        while (addr < totalMem && mem[addr] !== 0) {
          s += String.fromCharCode(mem[addr++]);
        }
        return s;
      },
      yieldNow: function () {
        yieldRequested = true;
      },
      retryExtern: function () {
        pc -= 3;
        yieldRequested = true;
      },
      halt: function (code) {
        halted = true;
        vm.halted = true;
        exitCode = code | 0;
        vm.exitCode = exitCode;
        yieldRequested = true;
      },
      step: function (budget) {
        if (halted) return "halted";
        yieldRequested = false;
        var steps = budget || 100000;
        while (steps-- > 0) {
          var op = mem[pc++];
          if (op & 0x80) {
            sp -= 4;
            dv.setInt32(sp, op & 0x7F, true);
            continue;
          }
          var a, b, addr, off, v, target;
          switch (op) {
            case OP_RET:
              pc = callStack.pop();
              if (pc === 0xFFFFFFFF) {
                halted = true;
                vm.halted = true;
                exitCode = (sp < spTop) ? dv.getInt32(sp, true) : 0;
                vm.exitCode = exitCode;
                return "halted";
              }
              break;
            case OP_ENTER:
              fp -= dv.getUint32(pc, true);
              pc += 4;
              break;
            case OP_LEAVE:
              fp += dv.getUint32(pc, true);
              pc += 4;
              break;
            case OP_PUSH_0_32:
              sp -= 4;
              dv.setInt32(sp, 0, true);
              break;
            case OP_PUSH_I8:
              v = dv.getInt8(pc++);
              sp -= 4;
              dv.setInt32(sp, v, true);
              break;
            case OP_PUSH_W:
            case OP_PUSH_I32:
            case OP_PUSH_F:
            case OP_PUSH_DATA:
            case OP_PUSH_FN:
              v = dv.getInt32(pc, true);
              pc += 4;
              sp -= 4;
              dv.setInt32(sp, v, true);
              break;
            case OP_INC:
              dv.setInt32(sp, (dv.getInt32(sp, true) + 1) | 0, true);
              break;
            case OP_DEC:
              dv.setInt32(sp, (dv.getInt32(sp, true) - 1) | 0, true);
              break;
            case OP_ADD_IMM8:
              v = dv.getInt8(pc++);
              dv.setInt32(sp, (dv.getInt32(sp, true) + v) | 0, true);
              break;
            case OP_STATIC_GET:
            case OP_STATIC_GET32:
              addr = dv.getUint32(pc, true);
              pc += 4;
              sp -= 4;
              dv.setInt32(sp, dv.getInt32(addr, true), true);
              break;
            case OP_STATIC_SET:
            case OP_STATIC_SET32:
              addr = dv.getUint32(pc, true);
              pc += 4;
              dv.setInt32(addr, dv.getInt32(sp, true), true);
              sp += 4;
              break;
            case OP_LOCAL_GET:
            case OP_LOCAL_GET32:
              off = dv.getUint32(pc, true);
              pc += 4;
              sp -= 4;
              dv.setInt32(sp, dv.getInt32(fp + off, true), true);
              break;
            case OP_LOCAL_SET:
            case OP_LOCAL_SET32:
              off = dv.getUint32(pc, true);
              pc += 4;
              dv.setInt32(fp + off, dv.getInt32(sp, true), true);
              sp += 4;
              break;
            case OP_LOCAL_ADDR:
              off = dv.getUint32(pc, true);
              pc += 4;
              sp -= 4;
              dv.setUint32(sp, fp + off, true);
              break;
            case OP_DUP:
            case OP_DUP32:
              v = dv.getInt32(sp, true);
              sp -= 4;
              dv.setInt32(sp, v, true);
              break;
            case OP_DROP:
            case OP_DROP32:
              sp += 4;
              break;
            case OP_SWAP:
            case OP_SWAP_W32:
            case OP_SWAP_32W:
            case OP_SWAP32:
              a = dv.getInt32(sp, true);
              b = dv.getInt32(sp + 4, true);
              dv.setInt32(sp, b, true);
              dv.setInt32(sp + 4, a, true);
              break;
            case OP_JMP:
              pc = dv.getUint32(pc, true);
              break;
            case OP_JZ:
              target = dv.getUint32(pc, true);
              pc += 4;
              v = dv.getInt32(sp, true);
              sp += 4;
              if (v === 0) pc = target;
              break;
            case OP_JTAB:
              v = dv.getUint32(sp, true);
              sp += 4;
              pc = dv.getUint32(pc + v * 4, true);
              break;
            case OP_CALL:
              target = dv.getUint32(pc, true);
              callStack.push(pc + 4);
              pc = target;
              break;
            case OP_ICALL:
              target = dv.getUint32(sp, true);
              sp += 4;
              callStack.push(pc);
              pc = target;
              break;
            case OP_CALL_EXTERN: {
              var id = dv.getUint16(pc, true);
              pc += 2;
              var name = img.externs[id];
              var fn = host && host.externs && host.externs[name];
              if (!fn) {
                throw new Error("Unsupported extern: " + name);
              }
              fn(vm);
              if (halted) return "halted";
              if (yieldRequested) return "yield";
              break;
            }
            case OP_ADD:
            case OP_ADD32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, (dv.getInt32(sp, true) + b) | 0, true);
              break;
            case OP_SUB:
            case OP_SUB32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, (dv.getInt32(sp, true) - b) | 0, true);
              break;
            case OP_MUL:
            case OP_MUL32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, Math.imul(dv.getInt32(sp, true), b), true);
              break;
            case OP_DIV:
            case OP_DIV32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, (dv.getInt32(sp, true) / b) | 0, true);
              break;
            case OP_MOD:
            case OP_MOD32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, (dv.getInt32(sp, true) % b) | 0, true);
              break;
            case OP_UDIV:
            case OP_UDIV32:
              b = dv.getUint32(sp, true); sp += 4;
              dv.setUint32(sp, (dv.getUint32(sp, true) / b) >>> 0, true);
              break;
            case OP_UMOD:
            case OP_UMOD32:
              b = dv.getUint32(sp, true); sp += 4;
              dv.setUint32(sp, (dv.getUint32(sp, true) % b) >>> 0, true);
              break;
            case OP_DIVMOD:
            case OP_DIVMOD32:
              b = dv.getInt32(sp, true);
              a = dv.getInt32(sp + 4, true);
              dv.setInt32(sp + 4, (a % b) | 0, true);
              dv.setInt32(sp, (a / b) | 0, true);
              break;
            case OP_UDIVMOD:
            case OP_UDIVMOD32:
              b = dv.getUint32(sp, true);
              a = dv.getUint32(sp + 4, true);
              dv.setUint32(sp + 4, (a % b) >>> 0, true);
              dv.setUint32(sp, (a / b) >>> 0, true);
              break;
            case OP_AND:
            case OP_AND32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getInt32(sp, true) & b, true);
              break;
            case OP_OR:
            case OP_OR32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getInt32(sp, true) | b, true);
              break;
            case OP_XOR:
            case OP_XOR32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getInt32(sp, true) ^ b, true);
              break;
            case OP_INVERT:
            case OP_INV32:
              dv.setInt32(sp, ~dv.getInt32(sp, true), true);
              break;
            case OP_LSHIFT:
            case OP_SHL32:
              b = dv.getUint32(sp, true); sp += 4;
              a = dv.getInt32(sp, true);
              dv.setInt32(sp, b >= 32 ? 0 : (a << b), true);
              break;
            case OP_ARSHIFT:
            case OP_ASHR32:
              b = dv.getUint32(sp, true); sp += 4;
              a = dv.getInt32(sp, true);
              dv.setInt32(sp, b >= 32 ? (a >> 31) : (a >> b), true);
              break;
            case OP_RSHIFT:
            case OP_RSHR32:
              b = dv.getUint32(sp, true); sp += 4;
              a = dv.getUint32(sp, true);
              dv.setUint32(sp, b >= 32 ? 0 : (a >>> b), true);
              break;
            case OP_FADD:
              b = dv.getFloat32(sp, true); sp += 4;
              dv.setFloat32(sp, dv.getFloat32(sp, true) + b, true);
              break;
            case OP_FSUB:
              b = dv.getFloat32(sp, true); sp += 4;
              dv.setFloat32(sp, dv.getFloat32(sp, true) - b, true);
              break;
            case OP_FMUL:
              b = dv.getFloat32(sp, true); sp += 4;
              dv.setFloat32(sp, dv.getFloat32(sp, true) * b, true);
              break;
            case OP_FDIV:
              b = dv.getFloat32(sp, true); sp += 4;
              dv.setFloat32(sp, dv.getFloat32(sp, true) / b, true);
              break;
            case OP_FNEG:
              dv.setFloat32(sp, -dv.getFloat32(sp, true), true);
              break;
            case OP_EQ:
            case OP_EQ32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getInt32(sp, true) === b ? -1 : 0, true);
              break;
            case OP_NE:
            case OP_NE32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getInt32(sp, true) !== b ? -1 : 0, true);
              break;
            case OP_LT:
            case OP_LT32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getInt32(sp, true) < b ? -1 : 0, true);
              break;
            case OP_GT:
            case OP_GT32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getInt32(sp, true) > b ? -1 : 0, true);
              break;
            case OP_LE:
            case OP_LE32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getInt32(sp, true) <= b ? -1 : 0, true);
              break;
            case OP_GE:
            case OP_GE32:
              b = dv.getInt32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getInt32(sp, true) >= b ? -1 : 0, true);
              break;
            case OP_ULT:
            case OP_ULT32:
              b = dv.getUint32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getUint32(sp, true) < b ? -1 : 0, true);
              break;
            case OP_UGT:
            case OP_UGT32:
              b = dv.getUint32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getUint32(sp, true) > b ? -1 : 0, true);
              break;
            case OP_ULE:
            case OP_ULE32:
              b = dv.getUint32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getUint32(sp, true) <= b ? -1 : 0, true);
              break;
            case OP_UGE:
            case OP_UGE32:
              b = dv.getUint32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getUint32(sp, true) >= b ? -1 : 0, true);
              break;
            case OP_FEQ:
              b = dv.getFloat32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getFloat32(sp, true) === b ? -1 : 0, true);
              break;
            case OP_FNE:
              b = dv.getFloat32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getFloat32(sp, true) !== b ? -1 : 0, true);
              break;
            case OP_FLT:
              b = dv.getFloat32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getFloat32(sp, true) < b ? -1 : 0, true);
              break;
            case OP_FGT:
              b = dv.getFloat32(sp, true); sp += 4;
              dv.setInt32(sp, dv.getFloat32(sp, true) > b ? -1 : 0, true);
              break;
            case OP_I8FETCH:
              addr = dv.getUint32(sp, true);
              dv.setInt32(sp, dv.getInt8(addr), true);
              break;
            case OP_U8FETCH:
              addr = dv.getUint32(sp, true);
              dv.setInt32(sp, mem[addr], true);
              break;
            case OP_I8STORE:
              addr = dv.getUint32(sp, true);
              v = dv.getInt32(sp + 4, true);
              sp += 8;
              mem[addr] = v & 0xFF;
              break;
            case OP_FETCH:
            case OP_FETCH32:
              addr = dv.getUint32(sp, true);
              dv.setInt32(sp, dv.getInt32(addr, true), true);
              break;
            case OP_STORE:
            case OP_STORE32:
              addr = dv.getUint32(sp, true);
              v = dv.getInt32(sp + 4, true);
              sp += 8;
              dv.setInt32(addr, v, true);
              break;
            case OP_U16FETCH:
              addr = dv.getUint32(sp, true);
              dv.setInt32(sp, dv.getUint16(addr, true), true);
              break;
            case OP_I16FETCH:
              addr = dv.getUint32(sp, true);
              dv.setInt32(sp, dv.getInt16(addr, true), true);
              break;
            case OP_STORE16:
              addr = dv.getUint32(sp, true);
              v = dv.getInt32(sp + 4, true);
              sp += 8;
              dv.setUint16(addr, v & 0xFFFF, true);
              break;
            case OP_BCOPY: {
              var len = dv.getUint32(sp, true);
              var src = dv.getUint32(sp + 4, true);
              var dst = dv.getUint32(sp + 8, true);
              sp += 12;
              if (len > 0) mem.copyWithin(dst, src, src + len);
              break;
            }
            case OP_SEXT:
              dv.setInt32(sp, dv.getInt8(sp), true);
              break;
            case OP_W2F:
              dv.setFloat32(sp, dv.getInt32(sp, true), true);
              break;
            case OP_F2W:
              dv.setInt32(sp, dv.getFloat32(sp, true) | 0, true);
              break;
            default:
              throw new Error("Unsupported opcode: " + op);
          }
        }
        return "running";
      }
    };
    return vm;
  }

  var VGA_PAL = (function () {
    var pal = new Uint32Array(256);
    var c16 = [
      0x000000, 0xAA0000, 0x00AA00, 0xAA5500, 0x0000AA, 0xAA00AA, 0x00AAAA, 0xAAAAAA,
      0x555555, 0xFF5555, 0x55FF55, 0xFFFF55, 0x5555FF, 0xFF55FF, 0x55FFFF, 0xFFFFFF
    ];
    var i;
    for (i = 0; i < 16; i++) pal[i] = c16[i];
    for (i = 16; i < 232; i++) {
      var idx = i - 16;
      var r = Math.floor(idx / 36);
      var g = Math.floor((idx % 36) / 6);
      var b = idx % 6;
      pal[i] = ((r ? r * 40 + 55 : 0) << 16) |
               ((g ? g * 40 + 55 : 0) << 8) |
               (b ? b * 40 + 55 : 0);
    }
    for (i = 232; i < 256; i++) {
      var v = (i - 232) * 10 + 8;
      pal[i] = (v << 16) | (v << 8) | v;
    }
    return pal;
  })();

  function vgaNearest(r, g, b, pal) {
    pal = pal || VGA_PAL;
    var best = 0, bestD = 1e9;
    for (var i = 0; i < 256; i++) {
      var c = pal[i];
      var dr = r - ((c >> 16) & 255);
      var dg = g - ((c >> 8) & 255);
      var db = b - (c & 255);
      var d = dr * dr + dg * dg + db * db;
      if (d < bestD) { bestD = d; best = i; }
    }
    return best;
  }

  function decodeBase64(b64) {
    var bin = atob(b64.replace(/\s+/g, ""));
    var out = new Uint8Array(bin.length);
    for (var i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
  }

  function encodeBase64(u8) {
    var bin = "";
    for (var i = 0; i < u8.length; i++) bin += String.fromCharCode(u8[i]);
    return btoa(bin);
  }

  var GFX_FONT8 = decodeBase64("AAAAAAAAAAAYGBgYGAAYAGxsJAAAAAAAJH4kJH4kAAAYPmA8BnwYAGJkCBAmRgAAOEQ4VEg0AAAYGBAAAAAAAAwYMDAwGAwAMBgMDAwYMAAAJBh+GCQAAAAYGH4YGAAAAAAAABgYMAAAAAB+AAAAAAAAAAAAGBgAAgQIECBAAAA8Zm52ZmY8ABg4GBgYGH4APGYGHDBgfgA8ZgYcBmY8AAwcPGx+DAwAfmB8BgZmPAA8YHxmZmY8AH4GDBgYGBgAPGZmPGZmPAA8ZmY+Bgw4AAAYGAAYGAAAABgYABgYMAAGDBgwGAwGAAAAfgB+AAAAYDAYDBgwYAA8ZgYcGAAYADxmbmpuYDwAGDxmZn5mZgB8ZmZ8ZmZ8ADxmYGBgZjwAeGxmZmZseAB+YGB4YGB+AH5gYHhgYGAAPGZgbmZmPgBmZmZ+ZmZmADwYGBgYGDwAHgwMDGxsOABmbHhweGxmAGBgYGBgYH4AY3d/a2NjYwBmdn5+bmZmADxmZmZmZjwAfGZmfGBgYAA8ZmZmamw2AHxmZnxsZmYAPGZgPAZmPAB+GBgYGBgYAGZmZmZmZjwAZmZmZmY8GABjY2Nrf3djAGZmPBg8ZmYAZmZmPBgYGAB+BgwYMGB+ADwwMDAwMDwAQCAQCAQCAAA8DAwMDAw8ABg8ZgAAAAAAAAAAAAAAfgAwGAwAAAAAAAAAPAY+Zj4AYGB8ZmZmfAAAADxgYGA8AAYGPmZmZj4AAAA8Zn5gPAAcMHwwMDAwAAAAPmZmPgY8YGB8ZmZmZgAYADgYGBg8AAwAHAwMDGw4YGBmbHhsZgA4GBgYGBg8AAAAZn9/a2MAAAB8ZmZmZgAAADxmZmY8AAAAfGZmfGBgAAA+ZmY+BgYAAG5wYGBgAAAAPmA8BnwAMDB8MDA2HAAAAGZmZmY+AAAAZmZmPBgAAABja39/NgAAAGY8GDxmAAAAZmZmPgY8AAB+DBgwfgAOGBhwGBgOABgYGBgYGBgAcBgYDhgYcAA2bAAAAAAAAA==");

  function createVfs(opts) {
    opts = opts || {};
    var storagePrefix = opts.storagePrefix || null;
    var entries = Object.create(null);
    entries[""] = { dir: true, data: null, mtime: Date.now(), ro: false };

    function getFds(vm) {
      return vm._vfsFds || (vm._vfsFds = new Array(16));
    }

    function getDirs(vm) {
      return vm._vfsDirs || (vm._vfsDirs = new Array(8));
    }

    function normPath(p) {
      if (!p || p === ".") return "";
      var parts = p.replace(/\\/g, "/").split("/");
      var out = [];
      for (var i = 0; i < parts.length; i++) {
        var seg = parts[i];
        if (!seg || seg === ".") continue;
        if (seg === "..") {
          if (out.length > 0) out.pop();
        } else {
          out.push(seg);
        }
      }
      return out.join("/");
    }

    function parentOf(p) {
      var idx = p.lastIndexOf("/");
      return idx < 0 ? "" : p.slice(0, idx);
    }

    function saveStorage(p) {
      if (!storagePrefix || typeof localStorage === "undefined") return;
      try {
        var e = entries[p];
        if (!e) {
          localStorage.removeItem(storagePrefix + p);
        } else {
          localStorage.setItem(storagePrefix + p, JSON.stringify({
            d: e.dir ? 1 : 0,
            m: e.mtime,
            b: e.data ? encodeBase64(e.data) : ""
          }));
        }
      } catch (err) {}
    }

    if (storagePrefix && typeof localStorage !== "undefined") {
      try {
        for (var i = 0; i < localStorage.length; i++) {
          var k = localStorage.key(i);
          if (k && k.indexOf(storagePrefix) === 0) {
            var p = normPath(k.slice(storagePrefix.length));
            var obj = JSON.parse(localStorage.getItem(k));
            if (obj && p !== "") {
              entries[p] = {
                dir: !!obj.d,
                data: obj.d ? null : decodeBase64(obj.b || ""),
                mtime: obj.m || Date.now(),
                ro: false
              };
            }
          }
        }
      } catch (err) {}
    }

    function readBytes(vm, addr, len) {
      var s = "";
      for (var i = 0; i < len; i++) s += String.fromCharCode(vm.mem[(addr + i) >>> 0]);
      return s;
    }

    function hasChildren(dirPath) {
      var prefix = dirPath ? dirPath + "/" : "";
      for (var k in entries) {
        if (k === "" || k === dirPath) continue;
        if (prefix === "" || k.indexOf(prefix) === 0) return true;
      }
      return false;
    }

    function flushFd(slot) {
      if (slot && slot.dirty) {
        slot.dirty = false;
        saveStorage(slot.path);
      }
    }

    var externs = {
      vm_fsopen: function (vm) {
        var mode = vm.popI32();
        var len = vm.popI32();
        var addr = vm.popU32();
        if (mode < 0 || mode > 3 || len <= 0) { vm.pushI32(-1); return; }
        var p = normPath(readBytes(vm, addr, len));
        if (p === "") { vm.pushI32(-1); return; }
        var fds = getFds(vm);
        var slotIdx = -1;
        for (var i = 0; i < fds.length; i++) {
          if (!fds[i]) { slotIdx = i; break; }
        }
        if (slotIdx < 0) { vm.pushI32(-1); return; }
        var e = entries[p];
        if (mode === 0 || mode === 3) {
          if (!e || e.dir) { vm.pushI32(-1); return; }
          fds[slotIdx] = { path: p, entry: e, pos: 0, mode: mode, dirty: false };
          vm.pushI32(slotIdx);
          return;
        }
        var par = parentOf(p);
        if (!entries[par] || !entries[par].dir) { vm.pushI32(-1); return; }
        if (mode === 1) {
          if (e && e.dir) { vm.pushI32(-1); return; }
          e = { dir: false, data: new Uint8Array(0), mtime: Date.now(), ro: false };
          entries[p] = e;
          fds[slotIdx] = { path: p, entry: e, pos: 0, mode: 1, dirty: true };
          vm.pushI32(slotIdx);
          return;
        }
        if (e && e.dir) { vm.pushI32(-1); return; }
        if (!e) {
          e = { dir: false, data: new Uint8Array(0), mtime: Date.now(), ro: false };
          entries[p] = e;
        }
        fds[slotIdx] = { path: p, entry: e, pos: e.data.length, mode: 2, dirty: true };
        vm.pushI32(slotIdx);
      },
      vm_fsclose: function (vm) {
        var fd = vm.popI32();
        var fds = getFds(vm);
        var slot = (fd >= 0 && fd < fds.length) ? fds[fd] : null;
        if (!slot) { vm.pushI32(-1); return; }
        flushFd(slot);
        fds[fd] = null;
        vm.pushI32(0);
      },
      vm_fsread: function (vm) {
        var len = vm.popI32();
        var buf = vm.popU32();
        var fd = vm.popI32();
        var fds = getFds(vm);
        var slot = (fd >= 0 && fd < fds.length) ? fds[fd] : null;
        if (!slot || len < 0 || slot.mode === 2) { vm.pushI32(-1); return; }
        if (len === 0) { vm.pushI32(0); return; }
        var d = slot.entry.data;
        var avail = d.length - slot.pos;
        if (avail <= 0) { vm.pushI32(0); return; }
        var n = Math.min(len, avail);
        vm.mem.set(d.subarray(slot.pos, slot.pos + n), buf);
        slot.pos += n;
        vm.pushI32(n);
      },
      vm_fswrite: function (vm) {
        var len = vm.popI32();
        var buf = vm.popU32();
        var fd = vm.popI32();
        var fds = getFds(vm);
        var slot = (fd >= 0 && fd < fds.length) ? fds[fd] : null;
        if (!slot || len < 0 || slot.mode === 0) { vm.pushI32(-1); return; }
        if (len === 0) { vm.pushI32(0); return; }
        var e = slot.entry;
        var pos = (slot.mode === 2) ? e.data.length : slot.pos;
        var need = pos + len;
        if (need > e.data.length) {
          var next = new Uint8Array(need);
          next.set(e.data, 0);
          e.data = next;
        }
        e.data.set(vm.mem.subarray(buf, buf + len), pos);
        e.mtime = Date.now();
        slot.pos = need;
        slot.dirty = true;
        vm.pushI32(len);
      },
      vm_fsseek: function (vm) {
        var pos = vm.popI32();
        var fd = vm.popI32();
        var fds = getFds(vm);
        var slot = (fd >= 0 && fd < fds.length) ? fds[fd] : null;
        if (!slot || pos < 0) { vm.pushI32(-1); return; }
        slot.pos = pos;
        vm.pushI32(0);
      },
      vm_fspos: function (vm) {
        var fd = vm.popI32();
        var fds = getFds(vm);
        var slot = (fd >= 0 && fd < fds.length) ? fds[fd] : null;
        vm.pushI32(slot ? slot.pos : -1);
      },
      vm_fssize: function (vm) {
        var fd = vm.popI32();
        var fds = getFds(vm);
        var slot = (fd >= 0 && fd < fds.length) ? fds[fd] : null;
        vm.pushI32(slot ? slot.entry.data.length : -1);
      },
      vm_fsflush: function (vm) {
        var fd = vm.popI32();
        var fds = getFds(vm);
        var slot = (fd >= 0 && fd < fds.length) ? fds[fd] : null;
        if (!slot) { vm.pushI32(-1); return; }
        flushFd(slot);
        vm.pushI32(0);
      },
      vm_fsdelete: function (vm) {
        var len = vm.popI32();
        var addr = vm.popU32();
        if (len <= 0) { vm.pushI32(-1); return; }
        var p = normPath(readBytes(vm, addr, len));
        var e = entries[p];
        if (!e || e.dir) { vm.pushI32(-1); return; }
        delete entries[p];
        saveStorage(p);
        vm.pushI32(0);
      },
      vm_fsrename: function (vm) {
        var newLen = vm.popI32();
        var newAddr = vm.popU32();
        var oldLen = vm.popI32();
        var oldAddr = vm.popU32();
        if (oldLen <= 0 || newLen <= 0) { vm.pushI32(-1); return; }
        var oldP = normPath(readBytes(vm, oldAddr, oldLen));
        var newP = normPath(readBytes(vm, newAddr, newLen));
        var e = entries[oldP];
        if (!e || e.dir || entries[newP]) { vm.pushI32(-1); return; }
        var par = parentOf(newP);
        if (!entries[par] || !entries[par].dir) { vm.pushI32(-1); return; }
        entries[newP] = e;
        delete entries[oldP];
        saveStorage(oldP);
        saveStorage(newP);
        vm.pushI32(0);
      },
      vm_fsdiropen: function (vm) {
        var len = vm.popI32();
        var addr = vm.popU32();
        if (len < 0) { vm.pushI32(-1); return; }
        var p = normPath(len === 0 ? "" : readBytes(vm, addr, len));
        var e = entries[p];
        if (!e || !e.dir) { vm.pushI32(-1); return; }
        var dirs = getDirs(vm);
        var dd = -1;
        for (var i = 0; i < dirs.length; i++) {
          if (!dirs[i]) { dd = i; break; }
        }
        if (dd < 0) { vm.pushI32(-1); return; }
        var prefix = p ? p + "/" : "";
        var list = [];
        for (var k in entries) {
          if (k === "" || k === p) continue;
          if (prefix === "" || k.indexOf(prefix) === 0) {
            var rest = k.slice(prefix.length);
            if (rest.indexOf("/") < 0) list.push({ name: rest, entry: entries[k] });
          }
        }
        dirs[dd] = { list: list, idx: 0 };
        vm.pushI32(dd);
      },
      vm_fsdirread: function (vm) {
        var sizeOut = vm.popU32();
        var flagsOut = vm.popU32();
        var max = vm.popI32();
        var buf = vm.popU32();
        var dd = vm.popI32();
        var dirs = getDirs(vm);
        var d = (dd >= 0 && dd < dirs.length) ? dirs[dd] : null;
        if (!d || max < 0) { vm.pushI32(-1); return; }
        if (d.idx >= d.list.length) {
          vm.dv.setInt32(flagsOut, 0, true);
          vm.dv.setInt32(sizeOut, 0, true);
          vm.pushI32(0);
          return;
        }
        var item = d.list[d.idx];
        if (item.name.length > max) { vm.pushI32(-1); return; }
        d.idx++;
        for (var i = 0; i < item.name.length; i++) {
          vm.mem[buf + i] = item.name.charCodeAt(i) & 0xFF;
        }
        if (item.name.length < max) vm.mem[buf + item.name.length] = 0;
        var fl = (item.entry.dir ? 1 : 0) | (item.entry.ro ? 2 : 0);
        var sz = item.entry.dir ? 0 : item.entry.data.length;
        vm.dv.setInt32(flagsOut, fl, true);
        vm.dv.setInt32(sizeOut, sz, true);
        vm.pushI32(item.name.length);
      },
      vm_fsdirclose: function (vm) {
        var dd = vm.popI32();
        var dirs = getDirs(vm);
        if (dd < 0 || dd >= dirs.length || !dirs[dd]) { vm.pushI32(-1); return; }
        dirs[dd] = null;
        vm.pushI32(0);
      },
      vm_fsmkdir: function (vm) {
        var len = vm.popI32();
        var addr = vm.popU32();
        if (len <= 0) { vm.pushI32(-1); return; }
        var p = normPath(readBytes(vm, addr, len));
        if (p === "" || entries[p]) { vm.pushI32(-1); return; }
        var par = parentOf(p);
        if (!entries[par] || !entries[par].dir) { vm.pushI32(-1); return; }
        entries[p] = { dir: true, data: null, mtime: Date.now(), ro: false };
        saveStorage(p);
        vm.pushI32(0);
      },
      vm_fsrmdir: function (vm) {
        var len = vm.popI32();
        var addr = vm.popU32();
        if (len <= 0) { vm.pushI32(-1); return; }
        var p = normPath(readBytes(vm, addr, len));
        var e = entries[p];
        if (p === "" || !e || !e.dir || hasChildren(p)) { vm.pushI32(-1); return; }
        delete entries[p];
        saveStorage(p);
        vm.pushI32(0);
      },
      vm_fsstat: function (vm) {
        var mtimeOut = vm.popU32();
        var len = vm.popI32();
        var addr = vm.popU32();
        if (len < 0) { vm.dv.setInt32(mtimeOut, 0, true); vm.pushI32(-1); return; }
        var p = normPath(len === 0 ? "" : readBytes(vm, addr, len));
        var e = entries[p];
        if (!e) { vm.dv.setInt32(mtimeOut, 0, true); vm.pushI32(-1); return; }
        var mt = (Math.floor(e.mtime / 1000) & 0x7FFFFFFF) | 1;
        vm.dv.setInt32(mtimeOut, mt, true);
        vm.pushI32(e.dir ? 0 : e.data.length);
      }
    };

    function ensureParentDirs(p) {
      var parts = p.split("/");
      var cur = "";
      for (var i = 0; i < parts.length - 1; i++) {
        cur = cur ? (cur + "/" + parts[i]) : parts[i];
        if (!entries[cur]) {
          entries[cur] = { dir: true, data: null, mtime: Date.now(), ro: false };
          saveStorage(cur);
        }
      }
    }

    function writeFile(path, data) {
      var p = normPath(path);
      if (p === "" || (entries[p] && entries[p].dir)) return false;
      ensureParentDirs(p);
      var bytes = data instanceof Uint8Array ? data : new Uint8Array(data || 0);
      entries[p] = { dir: false, data: bytes, mtime: Date.now(), ro: false };
      saveStorage(p);
      return true;
    }

    function mkdir(path) {
      var p = normPath(path);
      if (p === "" || entries[p]) return false;
      var par = parentOf(p);
      if (!entries[par] || !entries[par].dir) return false;
      entries[p] = { dir: true, data: null, mtime: Date.now(), ro: false };
      saveStorage(p);
      return true;
    }

    function remove(path, recursive) {
      var p = normPath(path);
      var e = entries[p];
      if (p === "" || !e) return false;
      if (e.dir && hasChildren(p)) {
        if (!recursive) return false;
        var prefix = p + "/";
        var keys = Object.keys(entries);
        for (var i = 0; i < keys.length; i++) {
          if (keys[i].indexOf(prefix) === 0) {
            delete entries[keys[i]];
            saveStorage(keys[i]);
          }
        }
      }
      delete entries[p];
      saveStorage(p);
      return true;
    }

    function rename(oldPath, newPath) {
      var op = normPath(oldPath), np = normPath(newPath);
      if (op === "" || np === "" || op === np || !entries[op] || entries[np]) return false;
      var par = parentOf(np);
      if (!entries[par] || !entries[par].dir) return false;
      if (entries[op].dir && np.indexOf(op + "/") === 0) return false;
      var prefix = op + "/";
      var keys = Object.keys(entries);
      var toMove = [];
      for (var i = 0; i < keys.length; i++) {
        if (keys[i] === op || keys[i].indexOf(prefix) === 0) toMove.push(keys[i]);
      }
      for (var j = 0; j < toMove.length; j++) {
        var k = toMove[j];
        var nk = (k === op) ? np : (np + k.slice(op.length));
        entries[nk] = entries[k];
        delete entries[k];
        saveStorage(k);
        saveStorage(nk);
      }
      return true;
    }

    function clearStorage() {
      if (!storagePrefix || typeof localStorage === "undefined") return;
      try {
        var rm = [];
        for (var i = 0; i < localStorage.length; i++) {
          var k = localStorage.key(i);
          if (k && k.indexOf(storagePrefix) === 0) rm.push(k);
        }
        for (var j = 0; j < rm.length; j++) localStorage.removeItem(rm[j]);
      } catch (err) {}
    }

    return {
      entries: entries,
      normPath: normPath,
      writeFile: writeFile,
      mkdir: mkdir,
      remove: remove,
      rename: rename,
      clearStorage: clearStorage,
      externs: externs
    };
  }

  function parseExecArgs(s) {
    var out = [];
    var i = 0;
    while (i < s.length) {
      while (i < s.length && (s[i] === " " || s[i] === "\t")) i++;
      if (i >= s.length) break;
      var q = (s[i] === '"' || s[i] === "'") ? s[i++] : null;
      var tok = "";
      while (i < s.length) {
        if (q) {
          if (s[i] === q) { i++; break; }
          tok += s[i++];
        } else {
          if (s[i] === " " || s[i] === "\t") break;
          tok += s[i++];
        }
      }
      out.push(tok);
    }
    return out;
  }

  function makeSysExterns(getArgs, vfs, onExec) {
    function readStrLen(vm, addr, len) {
      var s = "";
      for (var i = 0; i < len; i++) s += String.fromCharCode(vm.mem[(addr + i) >>> 0]);
      return s;
    }
    return {
      vm_sysargc: function (vm) {
        vm.pushI32(getArgs().length);
      },
      vm_sysargv: function (vm) {
        var max = vm.popI32();
        var buf = vm.popU32();
        var idx = vm.popI32();
        var args = getArgs();
        if (idx < 0 || idx >= args.length || max < 0) { vm.pushI32(-1); return; }
        var s = String(args[idx]);
        var n = Math.min(s.length, max);
        for (var i = 0; i < n; i++) vm.mem[buf + i] = s.charCodeAt(i) & 0xFF;
        if (n < max) vm.mem[buf + n] = 0;
        vm.pushI32(n);
      },
      vm_syscwd: function (vm) {
        var max = vm.popI32();
        var buf = vm.popU32();
        if (max < 0) { vm.pushI32(-1); return; }
        if (max === 0) { vm.pushI32(0); return; }
        vm.mem[buf] = 47;
        if (max > 1) vm.mem[buf + 1] = 0;
        vm.pushI32(1);
      },
      vm_sysexec: function (vm) {
        var alen = vm.popI32();
        var argsAddr = vm.popU32();
        var plen = vm.popI32();
        var progAddr = vm.popU32();
        if (plen <= 0 || alen < 0) { vm.pushI32(-1); return; }
        var prog = readStrLen(vm, progAddr, plen);
        var p = vfs.normPath(prog);
        var e = vfs.entries[p];
        if (!e || e.dir || !e.data) { vm.pushI32(-1); return; }
        var argv = [prog].concat(parseExecArgs(alen > 0 ? readStrLen(vm, argsAddr, alen) : ""));
        onExec(vm, e.data, argv);
      }
    };
  }

  function createBrowserHost(el, opts) {
    var FONT_FAMILY = 'ui-monospace, "SFMono-Regular", Menlo, Consolas, "Liberation Mono", monospace';
    var TERM_CELL_W = 8;
    var TERM_CELL_H = 16;
    var initW = opts.width || 320;
    var initH = opts.height || 240;
    var autoFit = (opts.fitWindow === true) || (opts.scale === "auto");
    var scale = autoFit ? 1 : (opts.scale || 2);
    var w = initW;
    var h = initH;
    var depth = 24;
    var pal = new Uint32Array(VGA_PAL);
    var color = 0xFFFFFF;
    var gfxActive = false;
    var gfxScale = 1;
    var idxFb = new Uint8Array(w * h);
    var startMs = Date.now();
    var ticks = 0;
    var nextVsyncTs = 0;
    var keyQueue = [];
    var keysDown = {};
    var inputEnabled = true;
    var resumeFn = null;
    var resumeToken = 0;
    function availSize() {
      var vv = (typeof window !== "undefined" && window.visualViewport) ? window.visualViewport : null;
      var vw = (vv && vv.width > 0) ? Math.floor(vv.width) : ((window && window.innerWidth) ? window.innerWidth : Math.round(initW * scale));
      var vh = (vv && vv.height > 0) ? Math.floor(vv.height) : ((window && window.innerHeight) ? window.innerHeight : Math.round(initH * scale));
      var ox = vv ? Math.round(vv.offsetLeft) : 0;
      var oy = vv ? Math.round(vv.offsetTop) : 0;
      return { vw: vw, vh: vh, ox: ox, oy: oy };
    }
    var initAv = availSize();
    var dispW = autoFit ? initAv.vw : Math.max(160, Math.round(initW * scale));
    var dispH = autoFit ? initAv.vh : Math.max(160, Math.round(initH * scale));
    var termCols = Math.min(255, Math.max(20, Math.floor(dispW / TERM_CELL_W)));
    var termRows = Math.min(255, Math.max(6, Math.floor(dispH / TERM_CELL_H)));
    var termPixelW = termCols * TERM_CELL_W;
    var termPixelH = termRows * TERM_CELL_H;
    var tx = 0, ty = 0, tfg = 7, tbg = 0, tscreenBg = 0, tcursor = 1;
    var termBuf = [];
    var termFg = [];
    var termBg = [];
    var termDirty = false;
    function makeRow(ch, fg, bg) {
      return {
        ch: new Array(termCols).fill(ch),
        fg: new Uint8Array(termCols).fill(fg),
        bg: new Uint8Array(termCols).fill(bg)
      };
    }
    for (var r = 0; r < termRows; r++) {
      var row = makeRow(" ", 7, 0);
      termBuf.push(row.ch); termFg.push(row.fg); termBg.push(row.bg);
    }

    var rootEl = el.shadowRoot || el.attachShadow({ mode: "open" });
    rootEl.innerHTML = "";
    var wrap = document.createElement("div");
    wrap.style.cssText = "position:relative;overflow:hidden;background:#000;outline:none;font-family:" + FONT_FAMILY + ";";
    wrap.tabIndex = 0;

    var gfxWrap = document.createElement("div");
    gfxWrap.style.cssText = "position:absolute;left:0;top:0;display:none;image-rendering:crisp-edges;image-rendering:pixelated;";

    var bgCanvas = document.createElement("canvas");
    bgCanvas.width = w;
    bgCanvas.height = h;
    bgCanvas.style.cssText = "position:absolute;left:0;top:0;width:" + w + "px;height:" + h + "px;image-rendering:crisp-edges;image-rendering:pixelated;";
    var ctx = bgCanvas.getContext("2d");
    ctx.imageSmoothingEnabled = false;
    ctx.fillStyle = "#000";
    ctx.fillRect(0, 0, w, h);

    ctx.font = "13px " + FONT_FAMILY;
    var m13 = ctx.measureText("MMMMMMMMMM").width / 10;
    var termFontPx = (m13 > 0) ? +(13 * TERM_CELL_W / m13).toFixed(3) : 13;

    var termPre = document.createElement("pre");
    termPre.setAttribute("role", "region");
    termPre.setAttribute("aria-label", "Terminal");
    termPre.style.cssText = "position:absolute;left:0;top:0;margin:0;padding:0;width:" + termPixelW + "px;height:" + termPixelH + "px;" +
      "background:#000;color:#aaa;font:" + termFontPx + "px/" + TERM_CELL_H + "px " + FONT_FAMILY + ";" +
      "font-variant-ligatures:none;white-space:pre;overflow:hidden;user-select:text;";

    gfxWrap.appendChild(bgCanvas);

    var sprCanvases = [];
    var sprPos = [];
    var sprImgs = [];
    for (var si = 0; si < 64; si++) {
      var sc = document.createElement("canvas");
      sc.style.cssText = "position:absolute;left:0;top:0;display:none;pointer-events:none;image-rendering:crisp-edges;image-rendering:pixelated;z-index:" + (64 - si) + ";";
      gfxWrap.appendChild(sc);
      sprCanvases.push(sc);
      sprPos.push({ x: 0, y: 0 });
    }

    function syncSpritesScale() {
      for (var i = 0; i < 64; i++) {
        var sc = sprCanvases[i];
        if (sc.width > 0 && sc.height > 0) {
          sc.style.width = Math.round(sc.width * gfxScale) + "px";
          sc.style.height = Math.round(sc.height * gfxScale) + "px";
        }
        sc.style.left = Math.round(sprPos[i].x * gfxScale) + "px";
        sc.style.top = Math.round(sprPos[i].y * gfxScale) + "px";
      }
    }

    wrap.appendChild(gfxWrap);
    wrap.appendChild(termPre);

    function resizeTerm(newCols, newRows) {
      if (newCols === termCols && newRows === termRows) return false;
      var oldCols = termCols;
      var oldRows = termRows;
      termCols = newCols;
      termRows = newRows;
      termPixelW = termCols * TERM_CELL_W;
      termPixelH = termRows * TERM_CELL_H;
      var nextBuf = [], nextFg = [], nextBg = [];
      for (var r = 0; r < newRows; r++) {
        var row = makeRow(" ", tfg, tbg);
        if (r < oldRows) {
          var copyCols = Math.min(oldCols, newCols);
          for (var c = 0; c < copyCols; c++) {
            row.ch[c] = termBuf[r][c];
            row.fg[c] = termFg[r][c];
            row.bg[c] = termBg[r][c];
          }
        }
        nextBuf.push(row.ch); nextFg.push(row.fg); nextBg.push(row.bg);
      }
      termBuf = nextBuf;
      termFg = nextFg;
      termBg = nextBg;
      if (tx >= termCols) tx = termCols - 1;
      if (ty >= termRows) ty = termRows - 1;
      termPre.style.width = termPixelW + "px";
      termPre.style.height = termPixelH + "px";
      return true;
    }

    function updateLayout() {
      var av = availSize();
      if (autoFit) {
        el.style.display = "block";
        wrap.style.position = "fixed";
        wrap.style.left = av.ox + "px";
        wrap.style.top = av.oy + "px";
        wrap.style.width = av.vw + "px";
        wrap.style.height = av.vh + "px";
        el.style.width = av.vw + "px";
        el.style.height = av.vh + "px";
        if (gfxActive) {
          var s = (av.vw >= w && av.vh >= h)
            ? Math.max(1, Math.floor(Math.min(av.vw / w, av.vh / h)))
            : Math.min(av.vw / w, av.vh / h);
          gfxScale = s;
          var gw = Math.round(w * s);
          var gh = Math.round(h * s);
          gfxWrap.style.width = gw + "px";
          gfxWrap.style.height = gh + "px";
          gfxWrap.style.left = Math.max(0, Math.floor((av.vw - gw) / 2)) + "px";
          gfxWrap.style.top = Math.max(0, Math.floor((av.vh - gh) / 2)) + "px";
          bgCanvas.style.width = gw + "px";
          bgCanvas.style.height = gh + "px";
          syncSpritesScale();
          gfxWrap.style.display = "block";
          termPre.style.display = "none";
          termPre.setAttribute("aria-hidden", "true");
        } else {
          var nc = Math.min(255, Math.max(20, Math.floor(av.vw / TERM_CELL_W)));
          var nr = Math.min(255, Math.max(6, Math.floor(av.vh / TERM_CELL_H)));
          var changed = resizeTerm(nc, nr);
          termPre.style.left = Math.max(0, Math.floor((av.vw - termPixelW) / 2)) + "px";
          termPre.style.top = Math.max(0, Math.floor((av.vh - termPixelH) / 2)) + "px";
          gfxWrap.style.display = "none";
          termPre.style.display = "block";
          termPre.removeAttribute("aria-hidden");
          if (changed) { termDirty = true; if (typeof flushTerm === "function") flushTerm(); }
        }
        return;
      }
      el.style.display = "inline-block";
      if (gfxActive) {
        var effScale = scale;
        if (w * effScale > av.vw) effScale = Math.max(1, Math.floor(av.vw / w));
        gfxScale = effScale;
        var gw = Math.round(w * effScale);
        var gh = Math.round(h * effScale);
        wrap.style.width = gw + "px";
        wrap.style.height = gh + "px";
        el.style.width = gw + "px";
        el.style.height = gh + "px";
        gfxWrap.style.width = gw + "px";
        gfxWrap.style.height = gh + "px";
        gfxWrap.style.left = "0px";
        gfxWrap.style.top = "0px";
        bgCanvas.style.width = gw + "px";
        bgCanvas.style.height = gh + "px";
        syncSpritesScale();
        gfxWrap.style.display = "block";
        termPre.style.display = "none";
        termPre.setAttribute("aria-hidden", "true");
      } else {
        wrap.style.width = termPixelW + "px";
        wrap.style.height = termPixelH + "px";
        el.style.width = termPixelW + "px";
        el.style.height = termPixelH + "px";
        termPre.style.left = "0px";
        termPre.style.top = "0px";
        gfxWrap.style.display = "none";
        termPre.style.display = "block";
        termPre.removeAttribute("aria-hidden");
      }
    }
    updateLayout();
    window.addEventListener("resize", updateLayout);
    if (typeof window !== "undefined" && window.visualViewport) {
      window.visualViewport.addEventListener("resize", updateLayout);
      window.visualViewport.addEventListener("scroll", updateLayout);
    }
    rootEl.appendChild(wrap);

    var TERM_PAL = [
      0x000000, 0xAA0000, 0x00AA00, 0xCCAA00, 0x0000AA, 0xAA00AA, 0x00AAAA, 0xAAAAAA,
      0x555555, 0xFF5555, 0x55FF55, 0xFFFF55, 0x5555FF, 0xFF55FF, 0x55FFFF, 0xFFFFFF
    ];

    function termCss(idx) {
      var rgb = TERM_PAL[idx & 15];
      return "#" + ("000000" + rgb.toString(16)).slice(-6);
    }

    function escHtml(s) {
      return s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
    }

    function flushTerm() {
      termDirty = false;
      termPre.style.background = termCss(tscreenBg);
      var html = "";
      var curX = (tcursor && !gfxActive && tx >= 0 && tx < termCols && ty >= 0 && ty < termRows) ? tx : -1;
      var curY = (curX >= 0) ? ty : -1;
      for (var y = 0; y < termRows; y++) {
        var ch = termBuf[y], fg = termFg[y], bg = termBg[y];
        var x = 0;
        while (x < termCols) {
          var cf = fg[x], cb = bg[x];
          var isCur = (y === curY && x === curX);
          var startX = x;
          var run = ch[x++];
          if (!isCur) {
            while (x < termCols && fg[x] === cf && bg[x] === cb && !(y === curY && x === curX)) {
              run += ch[x++];
            }
          }
          var rw = (x - startX) * TERM_CELL_W;
          var st = "display:inline-block;width:" + rw + "px;height:" + TERM_CELL_H + "px;line-height:" +
            TERM_CELL_H + "px;vertical-align:top;color:" + termCss(cf) + ";background:" + termCss(cb);
          if (isCur) {
            st += ";box-shadow:inset 0 -2px 0 " + termCss(cf);
          }
          html += "<span style=\"" + st + "\">" + escHtml(run) + "</span>";
        }
        if (y + 1 < termRows) html += "\n";
      }
      termPre.innerHTML = html;
    }
    flushTerm();

    function renderTerm() {
      if (!termDirty) {
        termDirty = true;
        setTimeout(flushTerm, 0);
      }
    }

    function scrollTerm() {
      termBuf.shift(); termFg.shift(); termBg.shift();
      var row = makeRow(" ", tfg, tbg);
      termBuf.push(row.ch); termFg.push(row.fg); termBg.push(row.bg);
      ty = termRows - 1;
    }

    function termClear() {
      termBuf = []; termFg = []; termBg = [];
      for (var y = 0; y < termRows; y++) {
        var row = makeRow(" ", tfg, tbg);
        termBuf.push(row.ch); termFg.push(row.fg); termBg.push(row.bg);
      }
      tscreenBg = tbg;
      tx = 0; ty = 0;
      renderTerm();
    }

    function termPutChar(c) {
      if (c === 10) {
        tx = 0;
        ty++;
      } else if (c === 12) {
        termClear();
        return;
      } else if (c === 13) {
        tx = 0;
      } else if (c === 8) {
        if (tx > 0) tx--;
      } else {
        if (tx >= termCols) { tx = 0; ty++; }
        if (ty >= termRows) scrollTerm();
        termBuf[ty][tx] = String.fromCharCode(c);
        termFg[ty][tx] = tfg;
        termBg[ty][tx] = tbg;
        tx++;
      }
      if (ty >= termRows) scrollTerm();
      renderTerm();
    }

    function cssColor(c) {
      var rgb = (depth === 8) ? pal[c & 255] : (c & 0xFFFFFF);
      return "#" + ("000000" + rgb.toString(16)).slice(-6);
    }

    var keyInput = document.createElement("textarea");
    keyInput.setAttribute("autocapitalize", "off");
    keyInput.setAttribute("autocomplete", "off");
    keyInput.setAttribute("autocorrect", "off");
    keyInput.setAttribute("spellcheck", "false");
    keyInput.setAttribute("aria-hidden", "true");
    keyInput.style.cssText = "position:fixed;left:0;top:0;width:1px;height:1px;opacity:0;pointer-events:none;font-size:16px;border:0;padding:0;";
    function focusInput() {
      if (!inputEnabled) return;
      try { keyInput.focus({ preventScroll: true }); } catch (err) { try { keyInput.focus(); } catch (e2) {} }
    }
    el.addEventListener("focus", focusInput);
    wrap.addEventListener("mousedown", function () { focusInput(); });
    wrap.addEventListener("touchstart", function () { focusInput(); }, { passive: true });
    wrap.addEventListener("touchend", function () { focusInput(); }, { passive: true });
    wrap.appendChild(keyInput);

    window.addEventListener("keydown", function (e) {
      if (!inputEnabled) return;
      if (e.target && e.target !== keyInput && (e.target.tagName === "INPUT" || e.target.tagName === "TEXTAREA")) return;
      keysDown[e.code] = true;
      var k = 0;
      if (e.ctrlKey && !e.altKey && !e.metaKey && e.key.length === 1) {
        var uc = e.key.toUpperCase().charCodeAt(0);
        if (uc >= 65 && uc <= 90) k = uc - 64;
        else if (uc === 91) k = 27;
      } else if (e.key.length === 1 && !e.metaKey && !e.ctrlKey && !e.altKey) {
        k = e.key.charCodeAt(0);
      }
      else if (e.key === "Enter") k = 13;
      else if (e.key === "Backspace") k = 8;
      else if (e.key === "Tab") k = 9;
      else if (e.key === "Escape") k = 27;
      else if (e.key === "ArrowUp") k = 128;
      else if (e.key === "ArrowDown") k = 129;
      else if (e.key === "ArrowLeft") k = 130;
      else if (e.key === "ArrowRight") k = 131;
      else if (e.key === "Home") k = 132;
      else if (e.key === "End") k = 133;
      else if (e.key === "PageUp") k = 134;
      else if (e.key === "PageDown") k = 135;
      else if (e.key === "Delete") k = 136;
      else if (e.key === "F3") k = 137;
      else if (e.key === "F10") k = 138;
      if (k !== 0) {
        keyQueue.push(k);
        e.preventDefault();
        if (e.target === keyInput) keyInput.value = "";
        if (resumeFn) { resumeToken++; var fn = resumeFn; resumeFn = null; fn(); }
      }
    });
    keyInput.addEventListener("input", function () {
      if (!inputEnabled) { keyInput.value = ""; return; }
      var v = keyInput.value;
      if (!v) return;
      keyInput.value = "";
      for (var i = 0; i < v.length; i++) {
        var ch = v.charCodeAt(i);
        keyQueue.push(ch === 10 ? 13 : ch);
      }
      if (resumeFn) { resumeToken++; var fn = resumeFn; resumeFn = null; fn(); }
    });
    window.addEventListener("keyup", function (e) { if (!inputEnabled) return; keysDown[e.code] = false; });

    var mouseEnabled = false;
    var mouseX = -1;
    var mouseY = -1;
    var mouseCol = 0;
    var mouseRow = 0;
    var mouseBtn = 0;
    function wakeInput() {
      if (resumeFn) { resumeToken++; var fn = resumeFn; resumeFn = null; fn(); }
    }
    function updateMousePos(e) {
      if (gfxActive) {
        var grect = bgCanvas.getBoundingClientRect();
        if (grect.width <= 0 || grect.height <= 0) return;
        var px = Math.floor((e.clientX - grect.left) * w / grect.width);
        var py = Math.floor((e.clientY - grect.top) * h / grect.height);
        mouseX = Math.max(0, Math.min(w - 1, px));
        mouseY = Math.max(0, Math.min(h - 1, py));
        mouseCol = mouseX >> 3;
        mouseRow = mouseY >> 3;
        return;
      }
      var rect = termPre.getBoundingClientRect();
      if (rect.width <= 0 || rect.height <= 0) return;
      var c = Math.floor((e.clientX - rect.left) * termCols / rect.width);
      var r = Math.floor((e.clientY - rect.top) * termRows / rect.height);
      mouseCol = Math.max(0, Math.min(termCols - 1, c));
      mouseRow = Math.max(0, Math.min(termRows - 1, r));
      mouseX = -1;
      mouseY = -1;
    }
    function domButtonsToMask(buttons) {
      return buttons & 7;
    }
    function onPointerDown(e, forGfx) {
      if (!inputEnabled) return;
      focusInput();
      if (!mouseEnabled || gfxActive !== forGfx) return;
      updateMousePos(e);
      var nb = domButtonsToMask(e.buttons);
      if (nb !== mouseBtn) {
        mouseBtn = nb;
        keyQueue.push(0x6000);
        wakeInput();
      }
      e.preventDefault();
    }
    function onTouchStart(e, forGfx) {
      if (!inputEnabled) return;
      focusInput();
      if (!mouseEnabled || gfxActive !== forGfx || e.touches.length === 0) return;
      updateMousePos(e.touches[0]);
      if (mouseBtn !== 1) {
        mouseBtn = 1;
        keyQueue.push(0x6000);
        wakeInput();
      }
      e.preventDefault();
    }
    function onTouchMove(e, forGfx) {
      if (!inputEnabled || !mouseEnabled || gfxActive !== forGfx || e.touches.length === 0) return;
      updateMousePos(e.touches[0]);
      e.preventDefault();
    }
    function endTouch(e, forGfx) {
      if (!inputEnabled) return;
      focusInput();
      if (!mouseEnabled || gfxActive !== forGfx) return;
      if (e.changedTouches && e.changedTouches.length > 0) updateMousePos(e.changedTouches[0]);
      if (mouseBtn !== 0) {
        mouseBtn = 0;
        keyQueue.push(0x6100);
        wakeInput();
      }
      e.preventDefault();
    }
    termPre.addEventListener("mousedown", function (e) { onPointerDown(e, false); });
    termPre.addEventListener("touchstart", function (e) { onTouchStart(e, false); }, { passive: false });
    termPre.addEventListener("touchmove", function (e) { onTouchMove(e, false); }, { passive: false });
    termPre.addEventListener("touchend", function (e) { endTouch(e, false); }, { passive: false });
    termPre.addEventListener("touchcancel", function (e) { endTouch(e, false); }, { passive: false });
    termPre.addEventListener("contextmenu", function (e) {
      if (mouseEnabled && !gfxActive) e.preventDefault();
    });
    gfxWrap.addEventListener("mousedown", function (e) { onPointerDown(e, true); });
    gfxWrap.addEventListener("touchstart", function (e) { onTouchStart(e, true); }, { passive: false });
    gfxWrap.addEventListener("touchmove", function (e) { onTouchMove(e, true); }, { passive: false });
    gfxWrap.addEventListener("touchend", function (e) { endTouch(e, true); }, { passive: false });
    gfxWrap.addEventListener("touchcancel", function (e) { endTouch(e, true); }, { passive: false });
    gfxWrap.addEventListener("contextmenu", function (e) {
      if (mouseEnabled && gfxActive) e.preventDefault();
    });
    window.addEventListener("mousemove", function (e) {
      if (!inputEnabled || !mouseEnabled) return;
      updateMousePos(e);
    });
    window.addEventListener("mouseup", function (e) {
      if (!inputEnabled || !mouseEnabled) return;
      updateMousePos(e);
      var nb = domButtonsToMask(e.buttons);
      if (nb !== mouseBtn) {
        mouseBtn = nb;
        keyQueue.push(0x6100);
        wakeInput();
      }
    });

    var audioCtx = null;
    var voices = [null, null, null, null];
    var vfs = opts.vfs || createVfs({ storagePrefix: opts.storagePrefix || null });
    var argsStack = [opts.args || ["prog.bc"]];
    var memSize = opts.memSize || (1024 * 1024);

    var externs = {
        putchar: function (vm) { var c = vm.popI32() & 0xFF; termPutChar(c); vm.pushI32(c); },
        vm_keyavail: function (vm) { vm.pushI32(keyQueue.length); },
        vm_key: function (vm) {
          if (keyQueue.length > 0) vm.pushI32(keyQueue.shift());
          else vm.retryExtern();
        },
        vm_mouse_enable: function (vm) {
          mouseEnabled = vm.popI32() !== 0;
          if (!mouseEnabled) mouseBtn = 0;
          termPre.style.userSelect = mouseEnabled ? "none" : "text";
          gfxWrap.style.userSelect = mouseEnabled ? "none" : "text";
        },
        vm_mouse_x: function (vm) { vm.pushI32(mouseX); },
        vm_mouse_y: function (vm) { vm.pushI32(mouseY); },
        vm_mouse_col: function (vm) { vm.pushI32(mouseCol); },
        vm_mouse_row: function (vm) { vm.pushI32(mouseRow); },
        vm_mouse_btn: function (vm) { vm.pushI32(mouseBtn); },
        vm_termwidth: function (vm) { vm.pushI32(termCols); },
        vm_termheight: function (vm) { vm.pushI32(termRows); },
        vm_termx: function (vm) { vm.pushI32(tx); },
        vm_termy: function (vm) { vm.pushI32(ty); },
        vm_termclear: function () {
          for (var y = 0; y < termRows; y++) {
            termBuf[y].fill(" "); termFg[y].fill(tfg); termBg[y].fill(tbg);
          }
          tscreenBg = tbg;
          tx = 0; ty = 0; renderTerm();
        },
        vm_termcleareol: function () {
          for (var x = tx; x < termCols; x++) {
            termBuf[ty][x] = " "; termFg[ty][x] = tfg; termBg[ty][x] = tbg;
          }
          renderTerm();
        },
        vm_termcleareos: function () {
          for (var x = tx; x < termCols; x++) {
            termBuf[ty][x] = " "; termFg[ty][x] = tfg; termBg[ty][x] = tbg;
          }
          for (var y = ty + 1; y < termRows; y++) {
            termBuf[y].fill(" "); termFg[y].fill(tfg); termBg[y].fill(tbg);
          }
          renderTerm();
        },
        vm_termgoto: function (vm) {
          var y = vm.popI32(), x = vm.popI32();
          tx = Math.max(0, Math.min(termCols - 1, x));
          ty = Math.max(0, Math.min(termRows - 1, y));
          if (tcursor) renderTerm();
        },
        vm_termcursor: function (vm) {
          var c = vm.popI32() ? 1 : 0;
          if (tcursor !== c) { tcursor = c; renderTerm(); }
        },
        vm_termfg: function (vm) { tfg = vm.popI32() & 15; },
        vm_termbg: function (vm) { tbg = vm.popI32() & 15; },
        vm_termreset: function () { tfg = 7; tbg = 0; renderTerm(); },
        vm_gfxwidth: function (vm) { vm.pushI32(w); },
        vm_gfxheight: function (vm) { vm.pushI32(h); },
        vm_winwidth: function (vm) { vm.pushI32(availSize().vw); },
        vm_winheight: function (vm) { vm.pushI32(availSize().vh); },
        vm_gfxdepth: function (vm) { vm.pushI32(depth); },
        vm_gfxcharw: function (vm) { vm.pushI32(8); },
        vm_gfxvsync: function (vm) {
          vm.yieldNow();
          function waitFrame(ts) {
            if (nextVsyncTs === 0) nextVsyncTs = ts;
            if (ts + 1.5 < nextVsyncTs) {
              requestAnimationFrame(waitFrame);
              return;
            }
            nextVsyncTs = Math.max(ts, nextVsyncTs + 1000 / 60);
            ticks++;
            if (resumeFn) { var f = resumeFn; resumeFn = null; f(); }
          }
          requestAnimationFrame(waitFrame);
        },
        vm_gfxticks: function (vm) { vm.pushI32(ticks | 0); },
        vm_gfxmode: function (vm) {
          var m = vm.popI32();
          pal.set(VGA_PAL);
          if (m === 2 || m === 3) {
            var av = availSize();
            w = av.vw; h = av.vh;
            depth = (m === 2) ? 8 : 24;
          } else {
            w = initW; h = initH;
            depth = (m === 0) ? 8 : 24;
          }
          bgCanvas.width = w; bgCanvas.height = h;
          idxFb = new Uint8Array(w * h);
          gfxActive = true;
          updateLayout();
          ctx.fillStyle = "#000";
          ctx.fillRect(0, 0, w, h);
          ctx.fillStyle = cssColor(color);
          ctx.strokeStyle = cssColor(color);
        },
        vm_gfxdone: function () {
          gfxActive = false;
          w = initW; h = initH;
          bgCanvas.width = w; bgCanvas.height = h;
          idxFb = new Uint8Array(w * h);
          for (var si = 0; si < 64; si++) sprCanvases[si].style.display = "none";
          updateLayout();
          flushTerm();
        },
        vm_gfxinit: function (vm) {
          var d = vm.popI32(), gh = vm.popI32(), gw = vm.popI32();
          depth = (d <= 8) ? 8 : 24;
          pal.set(VGA_PAL);
          if (gw > 0 && gh > 0) {
            w = gw; h = gh;
          } else {
            w = initW; h = initH;
          }
          bgCanvas.width = w; bgCanvas.height = h;
          idxFb = new Uint8Array(w * h);
          gfxActive = true;
          updateLayout();
          ctx.fillStyle = "#000";
          ctx.fillRect(0, 0, w, h);
          ctx.fillStyle = cssColor(color);
          ctx.strokeStyle = cssColor(color);
        },
        vm_gfxrgb: function (vm) {
          var b = vm.popI32() & 255, g = vm.popI32() & 255, r = vm.popI32() & 255;
          vm.pushI32(depth === 8 ? vgaNearest(r, g, b, pal) : ((r << 16) | (g << 8) | b));
        },
        vm_gfxsetpal: function (vm) {
          var b = vm.popI32() & 255, g = vm.popI32() & 255, r = vm.popI32() & 255, idx = vm.popI32() & 255;
          if (depth <= 8) {
            var nrgb = (r << 16) | (g << 8) | b;
            if (pal[idx] !== nrgb) {
              pal[idx] = nrgb;
              if (gfxActive) {
                var idata = ctx.getImageData(0, 0, w, h);
                var d = idata.data;
                for (var pi = 0; pi < idxFb.length; pi++) {
                  if (idxFb[pi] === idx) {
                    var o = pi << 2;
                    d[o] = r; d[o + 1] = g; d[o + 2] = b; d[o + 3] = 255;
                  }
                }
                ctx.putImageData(idata, 0, 0);
              }
            }
            if ((color & 255) === idx) {
              ctx.fillStyle = cssColor(color);
              ctx.strokeStyle = cssColor(color);
            }
          }
        },
        vm_gfxgetpal: function (vm) {
          vm.pushI32(pal[vm.popI32() & 255] & 0xFFFFFF);
        },
        vm_gfxcolor: function (vm) { color = vm.popI32(); ctx.fillStyle = cssColor(color); ctx.strokeStyle = cssColor(color); },
        vm_gfxpx: function (vm) {
          var y = vm.popI32(), x = vm.popI32();
          if (x < 0 || y < 0 || x >= w || y >= h) return;
          ctx.fillRect(x, y, 1, 1);
          if (depth <= 8) idxFb[y * w + x] = color & 255;
        },
        vm_gfxgetpx: function (vm) {
          var y = vm.popI32(), x = vm.popI32();
          if (x < 0 || y < 0 || x >= w || y >= h) { vm.pushI32(-1); return; }
          if (depth <= 8) { vm.pushI32(idxFb[y * w + x]); return; }
          var p = ctx.getImageData(x, y, 1, 1).data;
          vm.pushI32((p[0] << 16) | (p[1] << 8) | p[2]);
        },
        vm_gfxhline: function (vm) {
          var len = vm.popI32(), y = vm.popI32(), x = vm.popI32();
          if (y < 0 || y >= h || len <= 0) return;
          var x0 = Math.max(0, x), x1 = Math.min(w, x + len);
          if (x1 <= x0) return;
          ctx.fillRect(x0, y, x1 - x0, 1);
          if (depth <= 8) idxFb.fill(color & 255, y * w + x0, y * w + x1);
        },
        vm_gfxvline: function (vm) {
          var len = vm.popI32(), y = vm.popI32(), x = vm.popI32();
          if (x < 0 || x >= w || len <= 0) return;
          var y0 = Math.max(0, y), y1 = Math.min(h, y + len);
          if (y1 <= y0) return;
          ctx.fillRect(x, y0, 1, y1 - y0);
          if (depth <= 8) {
            var c8 = color & 255;
            for (var yy = y0; yy < y1; yy++) idxFb[yy * w + x] = c8;
          }
        },
        vm_gfxline: function (vm) {
          var y2 = vm.popI32(), x2 = vm.popI32(), y1 = vm.popI32(), x1 = vm.popI32();
          var c8 = color & 255;
          if (y1 === y2) {
            if (y1 < 0 || y1 >= h) return;
            var lx = Math.max(0, Math.min(x1, x2)), rx = Math.min(w - 1, Math.max(x1, x2));
            if (rx < lx) return;
            ctx.fillRect(lx, y1, rx - lx + 1, 1);
            if (depth <= 8) idxFb.fill(c8, y1 * w + lx, y1 * w + rx + 1);
            return;
          }
          if (x1 === x2) {
            if (x1 < 0 || x1 >= w) return;
            var ty0 = Math.max(0, Math.min(y1, y2)), by0 = Math.min(h - 1, Math.max(y1, y2));
            if (by0 < ty0) return;
            ctx.fillRect(x1, ty0, 1, by0 - ty0 + 1);
            if (depth <= 8) for (var yy = ty0; yy <= by0; yy++) idxFb[yy * w + x1] = c8;
            return;
          }
          var dx = Math.abs(x2 - x1), dy = Math.abs(y2 - y1);
          var sx = x1 < x2 ? 1 : -1, sy = y1 < y2 ? 1 : -1;
          var err = dx - dy;
          while (true) {
            if (x1 >= 0 && y1 >= 0 && x1 < w && y1 < h) {
              ctx.fillRect(x1, y1, 1, 1);
              if (depth <= 8) idxFb[y1 * w + x1] = c8;
            }
            if (x1 === x2 && y1 === y2) break;
            var e2 = err << 1;
            if (e2 > -dy) { err -= dy; x1 += sx; }
            if (e2 < dx) { err += dx; y1 += sy; }
          }
        },
        vm_gfxrect: function (vm) {
          var rh = vm.popI32(), rw = vm.popI32(), y = vm.popI32(), x = vm.popI32();
          if (rw <= 0 || rh <= 0) return;
          var c8 = color & 255;
          var x0 = Math.max(0, x), x1 = Math.min(w, x + rw);
          var y0 = Math.max(0, y), y1 = Math.min(h, y + rh);
          if (x1 > x0) {
            if (y >= 0 && y < h) { ctx.fillRect(x0, y, x1 - x0, 1); if (depth <= 8) idxFb.fill(c8, y * w + x0, y * w + x1); }
            var yb = y + rh - 1;
            if (yb >= 0 && yb < h) { ctx.fillRect(x0, yb, x1 - x0, 1); if (depth <= 8) idxFb.fill(c8, yb * w + x0, yb * w + x1); }
          }
          if (y1 > y0) {
            if (x >= 0 && x < w) { ctx.fillRect(x, y0, 1, y1 - y0); if (depth <= 8) for (var yy = y0; yy < y1; yy++) idxFb[yy * w + x] = c8; }
            var xr = x + rw - 1;
            if (xr >= 0 && xr < w) { ctx.fillRect(xr, y0, 1, y1 - y0); if (depth <= 8) for (var yy2 = y0; yy2 < y1; yy2++) idxFb[yy2 * w + xr] = c8; }
          }
        },
        vm_gfxfillrect: function (vm) {
          var rh = vm.popI32(), rw = vm.popI32(), y = vm.popI32(), x = vm.popI32();
          var x0 = Math.max(0, x), x1 = Math.min(w, x + rw);
          var y0 = Math.max(0, y), y1 = Math.min(h, y + rh);
          if (x1 <= x0 || y1 <= y0) return;
          ctx.fillRect(x0, y0, x1 - x0, y1 - y0);
          if (depth <= 8) {
            var c8 = color & 255;
            for (var yy = y0; yy < y1; yy++) idxFb.fill(c8, yy * w + x0, yy * w + x1);
          }
        },
        vm_gfxclear: function () {
          ctx.fillStyle = cssColor(color);
          ctx.fillRect(0, 0, w, h);
          if (depth <= 8) idxFb.fill(color & 255);
        },
        vm_gfxcircle: function (vm) {
          var r = vm.popI32(), cy = vm.popI32(), cx = vm.popI32();
          if (r < 0) return;
          var c8 = color & 255;
          function pplot(px, py) {
            if (px >= 0 && py >= 0 && px < w && py < h) {
              ctx.fillRect(px, py, 1, 1);
              if (depth <= 8) idxFb[py * w + px] = c8;
            }
          }
          var x = r, y = 0, err = 1 - r;
          while (x >= y) {
            pplot(cx + x, cy + y); pplot(cx + y, cy + x);
            pplot(cx - y, cy + x); pplot(cx - x, cy + y);
            pplot(cx - x, cy - y); pplot(cx - y, cy - x);
            pplot(cx + y, cy - x); pplot(cx + x, cy - y);
            y++;
            if (err < 0) err += (y << 1) + 1;
            else { x--; err += ((y - x) << 1) + 1; }
          }
        },
        vm_gfxfill: function (vm) {
          var sy = vm.popI32(), sx = vm.popI32();
          if (sx < 0 || sy < 0 || sx >= w || sy >= h) return;
          var idata = ctx.getImageData(0, 0, w, h);
          var d = idata.data;
          var c8 = color & 255;
          var rgb = (depth === 8) ? pal[c8] : (color & 0xFFFFFF);
          var fr = (rgb >> 16) & 255, fg = (rgb >> 8) & 255, fb = rgb & 255;
          var o0 = (sy * w + sx) * 4;
          var sr = d[o0], sg = d[o0 + 1], sb = d[o0 + 2];
          if (depth <= 8) {
            var targetIdx = idxFb[sy * w + sx];
            if (targetIdx === c8) return;
            var q8 = [sx, sy];
            while (q8.length > 0) {
              var y8 = q8.pop(), x8 = q8.pop();
              if (x8 < 0 || y8 < 0 || x8 >= w || y8 >= h) continue;
              var pi = y8 * w + x8;
              if (idxFb[pi] !== targetIdx) continue;
              idxFb[pi] = c8;
              var o8 = pi << 2;
              d[o8] = fr; d[o8 + 1] = fg; d[o8 + 2] = fb; d[o8 + 3] = 255;
              q8.push(x8 + 1, y8, x8 - 1, y8, x8, y8 + 1, x8, y8 - 1);
            }
            ctx.putImageData(idata, 0, 0);
            return;
          }
          if (sr === fr && sg === fg && sb === fb) return;
          var q = [sx, sy];
          while (q.length > 0) {
            var y = q.pop(), x = q.pop();
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            var o = (y * w + x) * 4;
            if (d[o] !== sr || d[o + 1] !== sg || d[o + 2] !== sb) continue;
            d[o] = fr; d[o + 1] = fg; d[o + 2] = fb; d[o + 3] = 255;
            q.push(x + 1, y, x - 1, y, x, y + 1, x, y - 1);
          }
          ctx.putImageData(idata, 0, 0);
        },
        vm_gfxtext: function (vm) {
          var len = vm.popI32(), sAddr = vm.popU32(), y = vm.popI32(), x = vm.popI32();
          var c8 = color & 255;
          ctx.fillStyle = cssColor(color);
          for (var i = 0; i < len; i++) {
            var ch = vm.mem[sAddr + i];
            if (ch < 32 || ch > 126) ch = 63;
            var base = (ch - 32) * 8;
            for (var r = 0; r < 8; r++) {
              var bits = GFX_FONT8[base + r];
              if (!bits) continue;
              var py = y + r;
              if (py < 0 || py >= h) continue;
              for (var c = 0; c < 8; c++) {
                if (bits & (0x80 >> c)) {
                  var px = x + c;
                  if (px >= 0 && px < w) {
                    ctx.fillRect(px, py, 1, 1);
                    if (depth <= 8) idxFb[py * w + px] = c8;
                  }
                }
              }
            }
            x += 8;
          }
        },
        vm_sprimg: function (vm) {
          var ncolors = vm.popI32(), palAddr = vm.popU32(), dataAddr = vm.popU32();
          var sh = vm.popI32(), sw = vm.popI32(), imgId = vm.popI32();
          if (imgId < 0 || imgId >= 256 || sw <= 0 || sw > 64 || sh <= 0 || sh > 64 || ncolors <= 0) {
            vm.pushI32(0); return;
          }
          var palStride = (depth <= 8) ? 1 : 3;
          var palRgb = new Uint32Array(ncolors + 1);
          for (var i = 0; i < ncolors; i++) {
            if (palStride === 1) {
              palRgb[i + 1] = pal[vm.mem[palAddr + i]];
            } else {
              var o = palAddr + i * 3;
              palRgb[i + 1] = (vm.mem[o] << 16) | (vm.mem[o + 1] << 8) | vm.mem[o + 2];
            }
          }
          var c = document.createElement("canvas");
          c.width = sw; c.height = sh;
          var sctx = c.getContext("2d");
          var idata = sctx.createImageData(sw, sh);
          for (var p = 0; p < sw * sh; p++) {
            var idx = vm.mem[dataAddr + p];
            var off = p * 4;
            if (idx === 0 || idx > ncolors) {
              idata.data[off + 3] = 0;
            } else {
              var rgb = palRgb[idx];
              idata.data[off] = (rgb >> 16) & 255;
              idata.data[off + 1] = (rgb >> 8) & 255;
              idata.data[off + 2] = rgb & 255;
              idata.data[off + 3] = 255;
            }
          }
          sctx.putImageData(idata, 0, 0);
          sprImgs[imgId] = c;
          vm.pushI32(-1);
        },
        vm_sprset: function (vm) {
          var imgId = vm.popI32(), id = vm.popI32();
          if (id < 0 || id >= 64 || !sprImgs[imgId]) return;
          var src = sprImgs[imgId], dst = sprCanvases[id];
          dst.width = src.width; dst.height = src.height;
          dst.style.width = Math.round(src.width * gfxScale) + "px";
          dst.style.height = Math.round(src.height * gfxScale) + "px";
          dst.getContext("2d").drawImage(src, 0, 0);
        },
        vm_sprpos: function (vm) {
          var y = vm.popI32(), x = vm.popI32(), id = vm.popI32();
          if (id < 0 || id >= 64) return;
          sprPos[id].x = x; sprPos[id].y = y;
          sprCanvases[id].style.left = Math.round(x * gfxScale) + "px";
          sprCanvases[id].style.top = Math.round(y * gfxScale) + "px";
        },
        vm_sprshow: function (vm) {
          var on = vm.popI32(), id = vm.popI32();
          if (id < 0 || id >= 64) { vm.pushI32(0); return; }
          sprCanvases[id].style.display = on ? "block" : "none";
          vm.pushI32(-1);
        },
        vm_sfxplay: function (vm) {
          var dur = vm.popI32(), wave = vm.popI32(), vol = vm.popI32(), freq = vm.popI32(), ch = vm.popI32();
          if (ch < 0 || ch >= 4 || typeof AudioContext === "undefined") return;
          if (!audioCtx) audioCtx = new AudioContext();
          if (voices[ch]) { try { voices[ch].stop(); } catch (e) {} }
          var osc = audioCtx.createOscillator(), gain = audioCtx.createGain();
          var types = ["square", "sawtooth", "triangle", "sine"];
          osc.type = types[wave & 3];
          osc.frequency.value = Math.max(20, freq);
          gain.gain.value = Math.max(0, Math.min(1, vol / 255)) * 0.2;
          osc.connect(gain); gain.connect(audioCtx.destination);
          osc.start();
          if (dur > 0) osc.stop(audioCtx.currentTime + dur / 1000);
          voices[ch] = osc;
        },
        vm_sfxstop: function (vm) {
          var ch = vm.popI32();
          if (ch >= 0 && ch < 4 && voices[ch]) { try { voices[ch].stop(); } catch (e) {} voices[ch] = null; }
        },
        vm_joycount: function (vm) {
          var gps = (typeof navigator !== "undefined" && navigator.getGamepads) ? navigator.getGamepads() : [];
          var n = 0;
          for (var i = 0; i < gps.length; i++) if (gps[i]) n++;
          vm.pushI32(n);
        },
        vm_joystate: function (vm) {
          var port = vm.popI32(), mask = 0;
          if (port === -1 || port === 0) {
            if (keysDown.ArrowUp || keysDown.KeyW) mask |= 1;
            if (keysDown.ArrowDown || keysDown.KeyS) mask |= 2;
            if (keysDown.ArrowLeft || keysDown.KeyA) mask |= 4;
            if (keysDown.ArrowRight || keysDown.KeyD) mask |= 8;
            if (keysDown.Space || keysDown.KeyZ) mask |= 16;
            if (keysDown.KeyX || keysDown.ShiftLeft) mask |= 32;
            if (keysDown.Tab) mask |= 64;
            if (keysDown.Enter) mask |= 128;
          }
          if (port >= 0 && typeof navigator !== "undefined" && navigator.getGamepads) {
            var gp = navigator.getGamepads()[port];
            if (gp) {
              if (gp.axes[1] < -0.5 || (gp.buttons[12] && gp.buttons[12].pressed)) mask |= 1;
              if (gp.axes[1] > 0.5 || (gp.buttons[13] && gp.buttons[13].pressed)) mask |= 2;
              if (gp.axes[0] < -0.5 || (gp.buttons[14] && gp.buttons[14].pressed)) mask |= 4;
              if (gp.axes[0] > 0.5 || (gp.buttons[15] && gp.buttons[15].pressed)) mask |= 8;
              if (gp.buttons[0] && gp.buttons[0].pressed) mask |= 16;
              if (gp.buttons[1] && gp.buttons[1].pressed) mask |= 32;
              if (gp.buttons[8] && gp.buttons[8].pressed) mask |= 64;
              if (gp.buttons[9] && gp.buttons[9].pressed) mask |= 128;
            }
          }
          vm.pushI32(mask);
        },
        vm_sysmillis: function (vm) { vm.pushI32((Date.now() - startMs) | 0); },
        vm_syssleep: function (vm) {
          var ms = vm.popI32();
          vm.yieldNow();
          var token = ++resumeToken;
          setTimeout(function () {
            if (resumeFn && token === resumeToken) {
              var f = resumeFn; resumeFn = null; f();
            }
          }, Math.max(0, ms));
        },
        vm_sysexit: function (vm) { vm.halt(vm.popI32()); }
      };
    for (var vk in vfs.externs) externs[vk] = vfs.externs[vk];
    var execStack = [];
    var sysEx = makeSysExterns(
      function () { return argsStack[argsStack.length - 1]; },
      vfs,
      function (parentVm, binBytes, childArgv) {
        parentVm.yieldNow();
        argsStack.push(childArgv);
        var childVm = createIr4VM(binBytes, hostObj, memSize);
        var frame = { parentVm: parentVm, parentResume: null };
        execStack.push(frame);
        function pumpChild() {
          var st = childVm.step(50000);
          if (st === "running") {
            setTimeout(pumpChild, 0);
          } else if (st === "yield") {
            if (termDirty) flushTerm();
            hostObj.setResume(pumpChild);
          } else {
            if (termDirty) flushTerm();
            execStack.pop();
            argsStack.pop();
            frame.parentVm.pushI32(childVm.exitCode);
            if (frame.parentResume) {
              var pr = frame.parentResume;
              frame.parentResume = null;
              pr();
            }
          }
        }
        setTimeout(pumpChild, 0);
      }
    );
    for (var sk in sysEx) externs[sk] = sysEx[sk];

    var hostObj = {
      setResume: function (fn) {
        if (execStack.length > 0 && !execStack[execStack.length - 1].parentResume) {
          execStack[execStack.length - 1].parentResume = fn;
        } else {
          resumeFn = fn;
        }
      },
      onYield: function (vm, kind, arg) {
        if (kind === "vsync") {
          ticks++;
          requestAnimationFrame(function () { if (resumeFn) { var f = resumeFn; resumeFn = null; f(); } });
        } else if (kind === "sleep") {
          setTimeout(function () { if (resumeFn) { var f = resumeFn; resumeFn = null; f(); } }, arg);
        }
      },
      flushTerm: function () {
        if (termDirty) flushTerm();
      },
      setInputEnabled: function (on) {
        inputEnabled = !!on;
        if (!inputEnabled) {
          keysDown = {};
          mouseBtn = 0;
        }
      },
      reset: function (newArgs) {
        resumeToken++;
        resumeFn = null;
        execStack.length = 0;
        argsStack.length = 0;
        argsStack.push(newArgs || opts.args || ["prog.bc"]);
        keyQueue.length = 0;
        keysDown = {};
        mouseEnabled = false;
        mouseX = -1; mouseY = -1; mouseCol = 0; mouseRow = 0; mouseBtn = 0;
        termPre.style.userSelect = "text";
        gfxWrap.style.userSelect = "text";
        for (var vi = 0; vi < 4; vi++) {
          if (voices[vi]) { try { voices[vi].stop(); } catch (e) {} voices[vi] = null; }
        }
        gfxActive = false;
        depth = 24;
        w = initW; h = initH;
        bgCanvas.width = w; bgCanvas.height = h;
        ctx.imageSmoothingEnabled = false;
        ctx.fillStyle = "#000";
        ctx.fillRect(0, 0, w, h);
        idxFb = new Uint8Array(w * h);
        pal.set(VGA_PAL);
        color = 0xFFFFFF;
        for (var si = 0; si < 64; si++) sprCanvases[si].style.display = "none";
        tfg = 7; tbg = 0; tscreenBg = 0; tcursor = 1;
        termClear();
        updateLayout();
        flushTerm();
        inputEnabled = true;
      },
      externs: externs
    };
    return hostObj;
  }

  if (typeof HTMLElement !== "undefined" && typeof customElements !== "undefined" &&
      !customElements.get("ir4-screen")) {
    var Ir4Screen = function () { return Reflect.construct(HTMLElement, [], Ir4Screen); };
    Ir4Screen.prototype = Object.create(HTMLElement.prototype);
    Ir4Screen.prototype.connectedCallback = function () {
      var b64 = this.getAttribute("data-bin");
      if (!b64) return;
      var w = parseInt(this.getAttribute("width") || "320", 10);
      var h = parseInt(this.getAttribute("height") || "240", 10);
      var scaleAttr = this.getAttribute("scale") || "2";
      var s = (scaleAttr === "auto") ? "auto" : parseFloat(scaleAttr);
      var fit = (this.getAttribute("fit") === "window") || (s === "auto");
      var mem = parseInt(this.getAttribute("mem") || "1048576", 10);
      var bytes = decodeBase64(b64);
      var host = createBrowserHost(this, { width: w, height: h, scale: s, fitWindow: fit });
      var self = this;
      var exitDiv = document.createElement("div");
      exitDiv.style.cssText = "display:none;position:absolute;inset:0;z-index:100;align-items:center;justify-content:center;background:rgba(0,0,0,0.55);";
      var restartBtn = document.createElement("button");
      restartBtn.type = "button";
      restartBtn.textContent = "Restart";
      restartBtn.style.cssText = "font:14px system-ui,-apple-system,sans-serif;padding:6px 16px;cursor:pointer;";
      exitDiv.appendChild(restartBtn);
      if (this.shadowRoot && this.shadowRoot.firstChild) {
        this.shadowRoot.firstChild.appendChild(exitDiv);
      }
      var vm = null;
      function start() {
        exitDiv.style.display = "none";
        host.reset();
        vm = createIr4VM(bytes, host, mem);
        pump();
      }
      function pump() {
        var st = vm.step(50000);
        if (st === "running") {
          setTimeout(pump, 0);
        } else {
          host.flushTerm();
          if (st === "yield") {
            host.setResume(pump);
          } else {
            host.setInputEnabled(false);
            exitDiv.style.display = "flex";
            restartBtn.focus();
          }
        }
      }
      restartBtn.addEventListener("click", function () {
        start();
        self.focus();
      });
      vm = createIr4VM(bytes, host, mem);
      pump();
    };
    customElements.define("ir4-screen", Ir4Screen);
  }

  function runCli(bytes, cliOpts) {
    cliOpts = cliOpts || {};
    var out = "";
    var gfxW = 320, gfxH = 240, gfxD = 24, gfxCol = 0, ticks = 0;
    var gfxPal = new Uint32Array(VGA_PAL);
    var gfxFb = new Int32Array(gfxW * gfxH);
    var tx = 0, ty = 0;
    function emitChar(c) {
      if (c === 10) { tx = 0; ty++; }
      else if (c === 13) { tx = 0; }
      else if (c === 8) { if (tx > 0) tx--; }
      else if (c >= 32) { tx++; }
      if (typeof process !== "undefined" && process.stdout) {
        process.stdout.write(String.fromCharCode(c));
      } else if (c === 10) {
        print(out);
        out = "";
      } else if (c !== 13) {
        out += String.fromCharCode(c);
      }
    }
    var vfs = cliOpts.vfs || createVfs();
    var argsStack = [cliOpts.args || ["prog.bc"]];
    var externs = {
        putchar: function (vm) { var c = vm.popI32() & 0xFF; emitChar(c); vm.pushI32(c); },
        vm_keyavail: function (vm) { vm.pushI32(0); },
        vm_key: function (vm) { vm.pushI32(0); },
        vm_mouse_enable: function (vm) { vm.popI32(); },
        vm_mouse_col: function (vm) { vm.pushI32(0); },
        vm_mouse_x: function (vm) { vm.pushI32(-1); },
        vm_mouse_y: function (vm) { vm.pushI32(-1); },
        vm_mouse_row: function (vm) { vm.pushI32(0); },
        vm_mouse_btn: function (vm) { vm.pushI32(0); },
        vm_termwidth: function (vm) { vm.pushI32(80); },
        vm_termheight: function (vm) { vm.pushI32(30); },
        vm_termx: function (vm) { vm.pushI32(tx); },
        vm_termy: function (vm) { vm.pushI32(ty); },
        vm_termclear: function () { tx = 0; ty = 0; },
        vm_termcleareol: function () {},
        vm_termcleareos: function () {},
        vm_termgoto: function (vm) { ty = vm.popI32(); tx = vm.popI32(); },
        vm_termcursor: function (vm) { vm.popI32(); },
        vm_termfg: function (vm) { vm.popI32(); },
        vm_termbg: function (vm) { vm.popI32(); },
        vm_termreset: function () {},
        vm_gfxwidth: function (vm) { vm.pushI32(gfxW); },
        vm_gfxheight: function (vm) { vm.pushI32(gfxH); },
        vm_winwidth: function (vm) { vm.pushI32(gfxW); },
        vm_winheight: function (vm) { vm.pushI32(gfxH); },
        vm_gfxdepth: function (vm) { vm.pushI32(gfxD); },
        vm_gfxcharw: function (vm) { vm.pushI32(8); },
        vm_gfxvsync: function () { ticks++; },
        vm_gfxticks: function (vm) { vm.pushI32(ticks++); },
        vm_gfxmode: function (vm) {
          var m = vm.popI32();
          gfxD = (m === 0 || m === 2) ? 8 : 24;
          gfxPal.set(VGA_PAL);
        },
        vm_gfxdone: function () {},
        vm_gfxinit: function (vm) {
          gfxD = vm.popI32(); gfxH = vm.popI32(); gfxW = vm.popI32();
          gfxPal.set(VGA_PAL);
          if (gfxW > 0 && gfxH > 0) gfxFb = new Int32Array(gfxW * gfxH);
        },
        vm_gfxrgb: function (vm) {
          var b = vm.popI32() & 255, g = vm.popI32() & 255, r = vm.popI32() & 255;
          vm.pushI32(gfxD === 8 ? vgaNearest(r, g, b, gfxPal) : ((r << 16) | (g << 8) | b));
        },
        vm_gfxsetpal: function (vm) {
          var b = vm.popI32() & 255, g = vm.popI32() & 255, r = vm.popI32() & 255, idx = vm.popI32() & 255;
          if (gfxD <= 8) gfxPal[idx] = (r << 16) | (g << 8) | b;
        },
        vm_gfxgetpal: function (vm) {
          vm.pushI32(gfxPal[vm.popI32() & 255] & 0xFFFFFF);
        },
        vm_gfxcolor: function (vm) { gfxCol = vm.popI32(); },
        vm_gfxpx: function (vm) {
          var y = vm.popI32(), x = vm.popI32();
          if (x >= 0 && y >= 0 && x < gfxW && y < gfxH) gfxFb[y * gfxW + x] = gfxCol;
        },
        vm_gfxgetpx: function (vm) {
          var y = vm.popI32(), x = vm.popI32();
          vm.pushI32((x < 0 || y < 0 || x >= gfxW || y >= gfxH) ? -1 : gfxFb[y * gfxW + x]);
        },
        vm_gfxhline: function (vm) { vm.popI32(); vm.popI32(); vm.popI32(); },
        vm_gfxvline: function (vm) { vm.popI32(); vm.popI32(); vm.popI32(); },
        vm_gfxline: function (vm) { vm.popI32(); vm.popI32(); vm.popI32(); vm.popI32(); },
        vm_gfxrect: function (vm) {
          var rh = vm.popI32(), rw = vm.popI32(), y = vm.popI32(), x = vm.popI32();
          for (var xx = x; xx < x + rw; xx++) {
            if (xx >= 0 && xx < gfxW) {
              if (y >= 0 && y < gfxH) gfxFb[y * gfxW + xx] = gfxCol;
              if (y + rh - 1 >= 0 && y + rh - 1 < gfxH) gfxFb[(y + rh - 1) * gfxW + xx] = gfxCol;
            }
          }
          for (var yy = y; yy < y + rh; yy++) {
            if (yy >= 0 && yy < gfxH) {
              if (x >= 0 && x < gfxW) gfxFb[yy * gfxW + x] = gfxCol;
              if (x + rw - 1 >= 0 && x + rw - 1 < gfxW) gfxFb[yy * gfxW + x + rw - 1] = gfxCol;
            }
          }
        },
        vm_gfxfillrect: function (vm) {
          var rh = vm.popI32(), rw = vm.popI32(), y = vm.popI32(), x = vm.popI32();
          for (var yy = y; yy < y + rh; yy++)
            for (var xx = x; xx < x + rw; xx++)
              if (xx >= 0 && yy >= 0 && xx < gfxW && yy < gfxH) gfxFb[yy * gfxW + xx] = gfxCol;
        },
        vm_gfxclear: function () { gfxFb.fill(gfxCol); },
        vm_gfxcircle: function (vm) { vm.popI32(); vm.popI32(); vm.popI32(); },
        vm_gfxfill: function (vm) {
          var sy = vm.popI32(), sx = vm.popI32();
          if (sx < 0 || sy < 0 || sx >= gfxW || sy >= gfxH) return;
          var target = gfxFb[sy * gfxW + sx];
          if (target === gfxCol) return;
          var q = [sx, sy];
          while (q.length > 0) {
            var y = q.pop(), x = q.pop();
            if (x < 0 || y < 0 || x >= gfxW || y >= gfxH) continue;
            if (gfxFb[y * gfxW + x] !== target) continue;
            gfxFb[y * gfxW + x] = gfxCol;
            q.push(x + 1, y, x - 1, y, x, y + 1, x, y - 1);
          }
        },
        vm_gfxtext: function (vm) {
          var len = vm.popI32(), sAddr = vm.popU32(), y = vm.popI32(), x = vm.popI32();
          for (var i = 0; i < len; i++) {
            var ch = vm.mem[sAddr + i];
            if (ch < 32 || ch > 126) ch = 63;
            var base = (ch - 32) * 8;
            for (var r = 0; r < 8; r++) {
              var bits = GFX_FONT8[base + r];
              if (!bits) continue;
              var py = y + r;
              if (py < 0 || py >= gfxH) continue;
              for (var c = 0; c < 8; c++) {
                if (bits & (0x80 >> c)) {
                  var px = x + c;
                  if (px >= 0 && px < gfxW) gfxFb[py * gfxW + px] = gfxCol;
                }
              }
            }
            x += 8;
          }
        },
        vm_sprimg: function (vm) {
          var n = vm.popI32(); vm.popU32(); vm.popU32();
          var sh = vm.popI32(), sw = vm.popI32(), id = vm.popI32();
          vm.pushI32((id >= 0 && id < 256 && sw > 0 && sw <= 64 && sh > 0 && sh <= 64 && n > 0) ? -1 : 0);
        },
        vm_sprset: function (vm) { vm.popI32(); vm.popI32(); },
        vm_sprpos: function (vm) { vm.popI32(); vm.popI32(); vm.popI32(); },
        vm_sprshow: function (vm) {
          var on = vm.popI32(), id = vm.popI32();
          vm.pushI32((id >= 0 && id < 64) ? -1 : 0);
        },
        vm_sfxplay: function (vm) { vm.popI32(); vm.popI32(); vm.popI32(); vm.popI32(); vm.popI32(); },
        vm_sfxstop: function (vm) { vm.popI32(); },
        vm_joycount: function (vm) { vm.pushI32(0); },
        vm_joystate: function (vm) { vm.popI32(); vm.pushI32(0); },
        vm_sysmillis: function (vm) { vm.pushI32(Date.now() & 0x7FFFFFFF); },
        vm_syssleep: function (vm) { vm.popI32(); },
        vm_sysexit: function (vm) { vm.halt(vm.popI32()); }
      };
    for (var vk in vfs.externs) externs[vk] = vfs.externs[vk];
    var host = { externs: externs };
    var sysEx = makeSysExterns(
      function () { return argsStack[argsStack.length - 1]; },
      vfs,
      function (parentVm, binBytes, childArgv) {
        argsStack.push(childArgv);
        var child = createIr4VM(binBytes, host);
        while (child.step(1000000) !== "halted") {}
        argsStack.pop();
        parentVm.pushI32(child.exitCode);
      }
    );
    for (var sk in sysEx) externs[sk] = sysEx[sk];
    var vm = createIr4VM(bytes, host);
    while (vm.step(1000000) !== "halted") {}
    if (out.length > 0 && typeof print === "function") print(out);
    if (typeof process !== "undefined" && process.stdout) {
      process.stdout.write(String(vm.exitCode) + "\n");
      process.exit(vm.exitCode);
    } else if (typeof print === "function") {
      print(String(vm.exitCode));
      if (vm.exitCode !== 0 && typeof quit === "function") quit(vm.exitCode);
    }
  }

  root.IR4VM = { parseIr4Bin: parseIr4Bin, createIr4VM: createIr4VM, createVfs: createVfs, createBrowserHost: createBrowserHost };

  if (typeof module !== "undefined" && module.exports) {
    module.exports = root.IR4VM;
  }

  if (typeof process !== "undefined" && process.versions && process.versions.node &&
      typeof require !== "undefined" && require.main === module && process.argv[2]) {
    var fs = require("fs");
    runCli(new Uint8Array(fs.readFileSync(process.argv[2])));
  } else if (typeof readFile === "function" && cliArgs && cliArgs.length > 0) {
    var bin = readFile(cliArgs[0], "binary");
    runCli(bin instanceof Uint8Array ? bin : new Uint8Array(bin));
  }
})(typeof globalThis !== "undefined" ? globalThis : this,
   typeof arguments !== "undefined" ? arguments : null);
