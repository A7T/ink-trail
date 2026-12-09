#!/usr/bin/env python3
"""Inspect the linked USB descriptor. Requires pyelftools (bundled with ESP-IDF).

This verifies advertised bytes, not enumeration or streaming on physical USB.
"""
import argparse
import json
from pathlib import Path
import struct
from elftools.elf.elffile import ELFFile

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--elf',type=Path,default=Path('build-uvc/ink_trail.elf'))
    ap.add_argument('--output',type=Path)
    args=ap.parse_args()
    with args.elf.open('rb') as f:
        elf=ELFFile(f)
        symbols=elf.get_section_by_name('.symtab').get_symbol_by_name('desc_fs_configuration')
        assert symbols and len(symbols)==1, 'One FS descriptor must be linked'
        symbol=symbols[0];section=elf.get_section(symbol['st_shndx'])
        offset=symbol['st_value']-section['sh_addr']
        data=section.data()[offset:offset+symbol['st_size']]
    result={'source':'ELF desc_fs_configuration','bytes':len(data),'formats':[], 'frames':[], 'endpoints':[],
            'hardware_enumeration_tested':False}
    position=0
    while position<len(data):
        length,kind=data[position:position+2]
        assert length>=2 and position+length<=len(data), 'Descriptor overrun'
        d=data[position:position+length]
        if kind==0x24 and length>=3:
            if d[2]==6:result['formats'].append({'index':d[3],'frames':d[4]})
            if d[2]==7:
                assert length==38 and d[25]==0, 'Expected continuous single-frame interval encoding'
                result['frames'].append({'index':d[3],'width':struct.unpack_from('<H',d,5)[0],
                    'height':struct.unpack_from('<H',d,7)[0],
                    'default_interval_100ns':struct.unpack_from('<I',d,21)[0],
                    'min_interval_100ns':struct.unpack_from('<I',d,26)[0],
                    'max_interval_100ns':struct.unpack_from('<I',d,30)[0]})
        if kind==5:result['endpoints'].append({'address':d[2],'type':d[3]&3,
            'max_packet_bytes':struct.unpack_from('<H',d,4)[0],'interval_usb_frames':d[6]})
        position+=length
    assert len(result['formats'])==1 and result['formats'][0]['frames']==1
    assert len(result['frames'])==1 and len(result['endpoints'])==1
    frame=result['frames'][0]
    assert (frame['width'],frame['height'])==(320,240)
    assert all(frame[k]==1250000 for k in ('default_interval_100ns','min_interval_100ns','max_interval_100ns'))
    endpoint=result['endpoints'][0]
    assert endpoint=={'address':129,'type':1,'max_packet_bytes':512,'interval_usb_frames':1}
    result['verified_mode']='MJPEG 320x240 @ 8 fps'
    result['descriptor_hex']=data.hex()
    text=json.dumps(result,indent=2)+'\n'
    if args.output:args.output.write_text(text)
    print(text,end='')

if __name__=='__main__':main()
