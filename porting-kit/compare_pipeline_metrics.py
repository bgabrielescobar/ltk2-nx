"""Record host submission experiments without extrapolating console FPS."""
import argparse
import hashlib
import json
from pathlib import Path
import re


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory',type=Path)
    args=parser.parse_args();root=args.directory
    modes={}
    for name in ('inline','merge','worker','combined'):
        log=root/name/'result.log';text=log.read_text()
        if 'CAPTURE_END pictures=' not in text or re.search(r'CAPTURE_REJECTED:|fatal:|dropped=[1-9]|unready=[1-9]',text):
            raise ValueError('Incomplete or rejected run: '+name)
        rows={}
        for line in text.splitlines():
            if line.startswith('RENDER_METRICS '):
                values={k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)}
                rows[values['copy']]=values
        modes[name]=dict(log_sha256=sha(log),metrics=rows,
            captures={p.name:sha(p) for p in sorted((root/name/'captures').glob('*.ppm'))})
    common_copies=set.intersection(*(set(m['metrics']) for m in modes.values()))
    if len(common_copies)<2:raise ValueError('Insufficient shared display-copy samples')
    last=max(common_copies);previous=max(n for n in common_copies if n<last)
    for mode in modes.values():
        a,b=mode['metrics'][previous],mode['metrics'][last]
        mode['shared_interval']=dict(first=previous,last=last,
            submissions_per_copy=(b['submissions']-a['submissions'])/(last-previous),
            texture_validations_per_copy=(b['texture_validations']-a['texture_validations'])/(last-previous))
        mode['metrics']={str(k):v for k,v in mode['metrics'].items()}
    comparisons={}
    for name in ('merge','worker','combined'):
        baseline=modes['inline']['captures'];other=modes[name]['captures']
        common=sorted(set(baseline)&set(other),key=lambda n:int(re.search(r'\d+',n)[0]))
        comparisons[name]=dict(equal=[n for n in common if baseline[n]==other[n]],
            different=[n for n in common if baseline[n]!=other[n]])
    report=dict(scope='Host llvmpipe only. Inputs are wall-clock scheduled, so same copy number can represent different animation times. Capture differences require review. No Switch FPS claim.',
        native_enabled=False,modes=modes,comparisons=comparisons)
    output=root/'comparison.json';output.write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(dict(report=str(output),shared_interval=[previous,last],
        submissions_per_copy={n:m['shared_interval']['submissions_per_copy'] for n,m in modes.items()},
        capture_matches={n:dict(equal=len(c['equal']),different=len(c['different'])) for n,c in comparisons.items()}),indent=2))


if __name__=='__main__':main()
