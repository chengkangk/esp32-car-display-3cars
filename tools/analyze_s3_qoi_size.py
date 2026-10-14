"""Measure all original JPEGs and RGB565-preserving QOI sizes without changing assets."""
import io
import json
import argparse
import numpy as np
from PIL import Image
from material_config import load_material, ordered_frames

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output', required=True)
args=parser.parse_args()
records=[]
for number,path in ordered_frames(load_material()):
    rgb=np.asarray(Image.open(path).convert('RGB')).astype(np.uint16)
    # Expand quantized RGB565 back into 8-bit RGB for a standard QOI file.
    rgb[:,:,0]=(rgb[:,:,0]>>3)*255//31
    rgb[:,:,1]=(rgb[:,:,1]>>2)*255//63
    rgb[:,:,2]=(rgb[:,:,2]>>3)*255//31
    stream=io.BytesIO()
    Image.fromarray(rgb.astype(np.uint8)).save(stream,format='QOI')
    records.append({'source_number':number,'jpeg_bytes':path.stat().st_size,'qoi565_bytes':len(stream.getvalue())})
    if number%60==0: print(f'{number}/720',flush=True)
result={'decoder':'Pillow RGB; size estimate only, device JPEG colors may differ',
        'count':len(records),'jpeg_total':sum(r['jpeg_bytes'] for r in records),
        'qoi565_total':sum(r['qoi565_bytes'] for r in records),'frames':records}
with open(args.output,'x',encoding='utf-8') as f:json.dump(result,f,indent=2)
print({k:v for k,v in result.items() if k!='frames'},flush=True)
