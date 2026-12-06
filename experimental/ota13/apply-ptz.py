#!/usr/bin/env python3
"""ONVIF discovery independent from motor readiness. Finite, bounded manual PTZ."""
from pathlib import Path
import sys
a=Path(sys.argv[1])
def rep(p,old,new):
    p=Path(p);s=p.read_text();assert s.count(old)==1,(p,old,s.count(old));p.write_text(s.replace(old,new))
p=Path("src/onvif_ptz.c")
rep(p,'#define REL "http://www.onvif.org/ver10/tptz/PanTiltSpaces/TranslationGenericSpace"','#define REL "http://www.onvif.org/ver10/tptz/PanTiltSpaces/TranslationGenericSpace"\n#define VEL "http://www.onvif.org/ver10/tptz/PanTiltSpaces/VelocityGenericSpace"')
rep(p,'"</tt:RelativePanTiltTranslationSpace>"','"</tt:RelativePanTiltTranslationSpace>"') if False else None
rep(p,' RANGE "</tt:RelativePanTiltTranslationSpace>"',' RANGE "</tt:RelativePanTiltTranslationSpace><tt:ContinuousPanTiltVelocitySpace><tt:URI>" VEL "</tt:URI>" RANGE "</tt:ContinuousPanTiltVelocitySpace>"')
rep(p,'</tt:DefaultRelativePanTiltTranslationSpace><tt:PanTiltLimits>','</tt:DefaultRelativePanTiltTranslationSpace><tt:DefaultContinuousPanTiltVelocitySpace>" VEL "</tt:DefaultContinuousPanTiltVelocitySpace><tt:DefaultPTZTimeout>PT2S</tt:DefaultPTZTimeout><tt:PanTiltLimits>')
rep(p,'''    return auth_is_configured()&&flag(S "ptz-calibrated")&&flag(S "ptz-network-enable")&&access("/tmp/alixer-media-stop",F_OK)!=0;
}''','''    return auth_is_configured()&&access("/tmp/alixer-media-stop",F_OK)!=0;
}
static int ptz_ready(void){
    return lsc_ptz_enabled()&&flag(S "ptz-calibrated")&&flag(S "ptz-network-enable")&&
           access("/tmp/alixer-ota-stage",F_OK)!=0;
}''')
rep(p,'    if(!lsc_ptz_enabled())return -1;','    if(!ptz_ready())return -1;')
rep(p,'</tt:Spaces></tptz:PTZConfigurationOptions>','</tt:Spaces><tt:PTZTimeout><tt:Min>PT0.1S</tt:Min><tt:Max>PT2S</tt:Max></tt:PTZTimeout></tptz:PTZConfigurationOptions>')
rep(p,'        int p=pos(0),t=pos(1);if(p<0||t<0)return fault(o,c,"Position unavailable");','''        if(!ptz_ready())return done(snprintf(o,c,ENV "<tptz:GetStatusResponse><tptz:PTZStatus><tt:MoveStatus><tt:PanTilt>UNKNOWN</tt:PanTilt></tt:MoveStatus><tt:Error>Calibration required</tt:Error></tptz:PTZStatus></tptz:GetStatusResponse>" END),c);
        int p=pos(0),t=pos(1);if(p<0||t<0)return fault(o,c,"Position unavailable");''')
rep(p,'    if(!strcmp(op,"ContinuousMove"))return fault(o,c,"ContinuousMove not enabled; use RelativeMove");','    if(!ptz_ready())return fault(o,c,"Local calibration and authorization required");')
rep(p,'    if(!strcmp(op,"AbsoluteMove")||!strcmp(op,"RelativeMove")){',r'''
    if(!strcmp(op,"ContinuousMove")){
        double x,y,seconds=2.0;int p=pos(0),t=pos(1);
        if(p<0||t<0||xy(body,&x,&y))return fault(o,c,"Invalid velocity or position");
        char timeout[32];const char *te;
        if(tag(body,"Timeout",&te)){
            if(value(body,"Timeout",timeout,sizeof(timeout))||strncmp(timeout,"PT",2))return fault(o,c,"Invalid timeout");
            char *end;errno=0;seconds=strtod(timeout+2,&end);
            if(errno||end==timeout+2||strcmp(end,"S")||!isfinite(seconds)||seconds<0.1||seconds>2.0)return fault(o,c,"Timeout outside supported 0.1 to 2 seconds");
        }
        if(x==0&&y==0)return execute("stop",NULL,NULL,1)?fault(o,c,"Stop rejected"):response(o,c,op);
        /* Finite lease, at most 2 s worth of steps, no blind motion.
         * Scale diagonals to the serial motor controller's combined budget. */
        double budget=180.0*seconds/(fmax(1.0,fabs(x)+fabs(y)));
        p-=(int)(x*budget);t+=(int)(y*budget);
        if(p<100)p=100;if(p>3768)p=3768;if(t<100)t=100;if(t>1037)t=1037;
        char a[16],b[16];snprintf(a,sizeof(a),"%d",p);snprintf(b,sizeof(b),"%d",t);
        return execute("goto",a,b,1)?fault(o,c,"Motion rejected"):response(o,c,op);
    }
    if(!strcmp(op,"AbsoluteMove")||!strcmp(op,"RelativeMove")){''')
# Stop at a chunk boundary, retaining coordinates only after verified completion.
p=Path("lsc-ptz.c")
rep(p,'        if(cancelled||flag(STOP_MARK)||!flag(MARK))return -1;','        if(cancelled||!flag(MARK))return -1;\n        if(flag(STOP_MARK))return 1;') if False else None
s=p.read_text()
old='if(cancelled||flag(STOP_MARK)||!flag(MARK))return -1;'
assert s.count(old)==2
s=s.replace(old,'if(cancelled||!flag(MARK))return -1;\n        if(flag(STOP_MARK))return 1;',1)
s=s.replace(old,'if(cancelled||!flag(MARK))return -1;',1)
p.write_text(s)
rep(p,'    if(move_to(fd[0],0,target[0],s[0])||move_to(fd[1],1,target[1],s[1]))goto done;','''    int m=move_to(fd[0],0,target[0],s[0]);
    if(!m)m=move_to(fd[1],1,target[1],s[1]);
    if(m<0)goto done;
    if(m>0){
        if(stop_all(fd)||get(fd[0],s[0])||get(fd[1],s[1])||!good(0,s[0])||!good(1,s[1]))goto done;
    }''')
# Keep the stop marker if it was received before motion starts; clear under lock only.
# Local explicit position reference is available for a known physical orientation.
rep(p,'    if(argc==3&&!strcmp(argv[1],"calibrate-center")&&!strcmp(argv[2],"I_HAVE_VERIFIED_MECHANICAL_CENTER")){','''    int ref[2]={totals[0]/2,totals[1]/2};
    int center=argc==3&&!strcmp(argv[1],"calibrate-center")&&!strcmp(argv[2],"I_HAVE_VERIFIED_MECHANICAL_CENTER");
    int known=argc==5&&!strcmp(argv[1],"reference-position")&&!strcmp(argv[4],"I_HAVE_VERIFIED_PHYSICAL_POSITION")&&
        !number(argv[2],100,totals[0]-100,&ref[0])&&!number(argv[3],100,totals[1]-100,&ref[1]);
    if(center||known){''')
rep(p,'int32_t cfg[5]={totals[i]/2,200,4096,totals[i],50};','int32_t cfg[5]={ref[i],200,4096,totals[i],50};')
# Invalidate earlier references before recalibration; never auto-enable remote motion.
print("PASS PTZ discovery/finite motion source anchors")
