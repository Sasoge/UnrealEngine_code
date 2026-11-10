"""Compile the actual scalar HLSL resolver as C++ and test temporal responses.

Complements GPU image tests: exact observation counts, isolated impulses, bright
and dark steps, and all supported band boundaries. Requires VS 2022 on Windows.
No Python reimplementation of the new state machine.
"""
from pathlib import Path
import json
import re
import struct
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
shader = (root / 'Engine/Shaders/Private/DeferredToonReflectionStabilization.usf').read_text()
function = shader.split('void ResolveAdaptiveReflectionBand(', 1)[1].split('\nvoid MainPS(', 1)[0]
function = 'void ResolveAdaptiveReflectionBand(' + function
function = re.sub(r'out (float|uint) (\w+)', r'\1& \2', function)
source = r'''
#include <algorithm>
#include <cmath>
#include <cassert>
#include <iostream>
using uint = unsigned int;
using std::abs; using std::min; using std::max; using std::clamp; using std::floor;
float saturate(float x) { return clamp(x, 0.0f, 1.0f); }
float lerp(float a, float b, float w) { return a+(b-a)*w; }
float ReflectionTemporalWeight = 0.8f;
float ReflectionHysteresis = 0.12f;
''' + function + r'''
struct State { float value; float band; uint metadata = 0; };
void advance(State& s, float x, bool adaptive) {
    float v, b; uint pending = 0;
    if (adaptive) ResolveAdaptiveReflectionBand(x, s.value, s.band, s.metadata, 1, 0, v, b, pending);
    else {
        v = lerp(x, clamp(s.value, x-.25f, x+.25f), ReflectionTemporalWeight);
        b = floor(v+.5f);
        if (abs(v-s.band) <= .5f+ReflectionHysteresis && abs(x-s.band) <= .5f+ReflectionHysteresis*1.5f) b=s.band;
    }
    s={v,b,uint(b)|16u|pending};
    assert(s.metadata <= 1023 && (s.metadata & 7u)==uint(b));
}
int settle(State s, float x, float expected, bool adaptive) {
    for (int i=1;i<=30;++i) { advance(s,x,adaptive); if(s.band==expected) return i; }
    return 31;
}
int main() {
    for(int n=2;n<=8;++n) for(int edge=0;edge<n-1;++edge) {
        State a{edge+.3f,float(edge)};
        for(int i=0;i<200;++i) { advance(a,edge+(i%2 ? .52f : .48f),true); assert(a.band==edge); }
        for(int i=0;i<200;++i) { advance(a,edge+(i%2 ? .70f : .30f),true); assert(a.band==edge); }
        for(int i=0;i<200;++i) { advance(a,edge+(i%2 ? .90f : .20f),true); assert(a.band==edge); }
        assert(settle({edge+.3f,float(edge)},edge+.66f,float(edge+1),true)==3);
        assert(settle({edge+.7f,float(edge+1)},edge+.34f,float(edge),true)==3);
    }
    assert(settle({.3f,0},1.7f,2,true)==1);
    assert(settle({3.7f,4},.3f,0,true)==1);
    int oldUp=settle({.3f,0},.66f,1,false), newUp=settle({.3f,0},.66f,1,true);
    int oldDown=settle({.7f,1},.34f,0,false), newDown=settle({.7f,1},.34f,0,true);
    assert(newUp<oldUp && newDown<oldDown);
    ReflectionHysteresis=0;
    State noHysteresis{.3f,0}; advance(noHysteresis,.66f,true);
    assert(noHysteresis.band==floor(noHysteresis.value+.5f));
    std::cout << "{\"legacy_step_observations\":[" << oldUp << "," << oldDown
      << "],\"adaptive_step_observations\":[" << newUp << "," << newDown
      << "],\"large_step_observations\":1,\"impulse_rejections\":\"pass\",\"band_counts\":\"2..8\"}";
}
'''
vcvars = Path('C:/Program Files/Microsoft Visual Studio/2022/Enterprise/VC/Auxiliary/Build/vcvars64.bat')
assert vcvars.exists()
for metadata in range(1024):
    assert struct.unpack('e', struct.pack('e', metadata))[0] == metadata
with tempfile.TemporaryDirectory(prefix='toon-reflection-response-') as tmp:
    folder = Path(tmp)
    (folder / 'response.cpp').write_text(source)
    (folder / 'compile.cmd').write_text('@echo off\ncall "' + str(vcvars) + '" >nul\ncl /nologo /EHsc /std:c++17 response.cpp /Fe:response.exe /Fo:response.obj\n')
    subprocess.run(['cmd.exe', '/d', '/c', str(folder / 'compile.cmd')], cwd=folder, check=True)
    result = subprocess.run([str(folder / 'response.exe')], cwd=folder, capture_output=True, text=True, check=True)
    print(json.dumps(json.loads(result.stdout), indent=2))
print('REFLECTION_BAND_RESPONSE_PASS')
