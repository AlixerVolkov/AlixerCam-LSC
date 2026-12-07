#!/usr/bin/env python3
"""RTSP backchannel renegotiation. Keep a single negotiated track per session."""
from pathlib import Path
p=Path("src/rtsp_server.c")
s=p.read_text()
old="!c->back_offered||!speaker_allowed()||idx!=0||c->back_setup||"
assert s.count(old)==1
s=s.replace(old,"!c->back_offered||!speaker_allowed()||idx!=0||")
old='''            send_response(c,"461 Unsupported Transport",cseq,NULL,NULL,NULL);return;
        }
        c->back_setup=1;c->back_rtp=a;c->back_rtcp=b;c->stream_idx=idx;'''
new=r'''            fprintf(stderr,"[rtsp] %s return SETUP rejected: unavailable or transport conflict\n",c->peer_str);
            send_response(c,"461 Unsupported Transport",cseq,NULL,NULL,NULL);return;
        }
        if(c->back_setup&&(a!=c->back_rtp||b!=c->back_rtcp)){
            fprintf(stderr,"[rtsp] %s return SETUP rejected: conflicting renegotiation\n",c->peer_str);
            send_response(c,"461 Unsupported Transport",cseq,NULL,NULL,NULL);return;
        }
        /* go2rtc Reconnect restores existing senders, then AddTrack may
         * request the same sender again. A repeated identical SETUP in
         * READY is idempotent, not a second speaker session. */
        fprintf(stderr,"[rtsp] %s return SETUP %s channel=%d\n",c->peer_str,c->back_setup?"repeated":"accepted",a);
        c->back_setup=1;c->back_rtp=a;c->back_rtcp=b;c->stream_idx=idx;'''
assert s.count(old)==1
s=s.replace(old,new)
old='''        /* Restore video fields if they had been set by an earlier
         * SETUP (typical sequence: SETUP video then SETUP audio). */
        if (video_was_setup) {'''
assert s.count(old)==1
s=s.replace(old,'''        /* Restore video fields even if there is no video track. Audio-only
         * clients must not spawn a video streamer on the audio channel. */
        {''')
s=s.replace('    int video_was_setup = (pre_xport != XPORT_NONE);\n','')
p.write_text(s)
print("PASS RTSP repeat SETUP and audio-only transport anchors")
