#!/data/data/com.termux/files/usr/bin/bash
# 由 divisor_expand.comp 重新生成内嵌 SPIR-V 头文件 src/divisor_spv.h
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$ROOT/build"
glslangValidator -V "$ROOT/src/divisor_expand.comp" -o "$ROOT/build/divisor_expand.spv"
python3 - "$ROOT/build/divisor_expand.spv" "$ROOT/src/divisor_spv.h" <<'PY'
import struct, sys
data = open(sys.argv[1], 'rb').read()
assert len(data) % 4 == 0 and len(data) > 0
words = struct.unpack('<%dI' % (len(data)//4), data)
lines = ['static const uint32_t kDivisorExpandSpv[] = {']
for i in range(0, len(words), 8):
    lines.append('    ' + ', '.join('0x%08x' % w for w in words[i:i+8]) + ',')
lines.append('};')
lines.append('#define K_DIVISOR_SPV_BYTES %d' % len(data))
open(sys.argv[2], 'w').write('\n'.join(lines) + '\n')
print('Generated %s (%d bytes SPIR-V)' % (sys.argv[2], len(data)))
PY
