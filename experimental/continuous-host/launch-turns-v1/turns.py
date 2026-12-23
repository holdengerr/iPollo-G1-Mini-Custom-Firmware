def turns(m,life,i,n):
    launches={}
    cutoffs={}
    completions=[]
    cutoff=0
    m.need(i+n<len(life))
    for j in range(1,n+1):
        job,confirmed,c,seen,t=m.fields(life[i+j-1],"LAUNCH",5)
        m.need(job==j and confirmed==1 and c>=1 and c in (cutoff,j) and seen<=1 and t<2**30)
        m.need(seen or t==0)
        if seen and j>1:
            m.need(launches[j-1] is not None and t>launches[j-1])
        launches[j]=t if seen else None
        cutoffs[j]=cutoff=c
    records={}
    for row in life[i+n:-1]:
        r=m.fields(row,"result",15)
        pid,g,t,extracted,queued,first,attempts=r[:7]
        m.need(g in launches and pid not in records and queued<=extracted<=1)
        m.need((extracted or not t) and (attempts or not first))
        m.need(not attempts or (queued and t<=first<2**30))
        start=launches[g]
        after=launches.get(g+1)
        if extracted:
            m.need(start is not None and start<=t<2**30 and (after is None or t<=after))
        if attempts:
            # A partial frame blocks launch. The last four grants must
            # all follow the most recent observed launch at completion.
            m.need(first>=t+3)
            for job,turn in launches.items():
                if turn is not None and turn<=first:
                    m.need(first>=turn+4 and cutoffs[job]<=g)
            m.need(all(abs(first-other)>=4 for other in completions))
            completions.append(first)
        records[pid]=dict(capture_job=g,extract_after_launch_turns=t-start if extracted else None,
            extract_on_next_launch_turn=(t==after) if extracted and after is not None else None,
            first_complete_minus_next_launch=first-after if attempts and after is not None else None)
    return dict(launch_turns=launches,results=records)
