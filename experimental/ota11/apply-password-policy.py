from pathlib import Path
import shutil,sys
# Executed from the already patched OTA10 ipcd source tree, before compilation.
src=Path(sys.argv[1]).resolve(); assets=Path(sys.argv[2]).resolve(); out=Path(sys.argv[3]).resolve()
assert not out.exists()
shutil.copytree(assets,out)
shutil.copyfile(src/"credentials.h",out/"credentials.h")
shutil.copyfile(src/"credentials.h","src/lsc_credentials.h")
def replace(p,a,b):
    s=p.read_text(); assert s.count(a)==1,(str(p),a,s.count(a));p.write_text(s.replace(a,b))
p=Path("src/cfgfile.c")
replace(p,'#include "ipcd.h"','#include "ipcd.h"\n#include "lsc_credentials.h"')
replace(p,'    FILE *f = fopen(IPCD_CONF_PATH, "r");','    if(lsc_credentials_read(IPCD_CONF_PATH,g_http_user,g_http_pass)<0) return -1;\n    FILE *f = fopen(IPCD_CONF_PATH, "r");')
replace(p,'        /* Strip comments */','        if(lsc_credential_key(line,NULL)) continue;\n        /* Strip comments (non-credential settings only) */')
replace(p,'fprintf(f, "http_pass     = %s\\n", g_http_pass);','fprintf(f, "http_pass=%s\\n", g_http_pass);')
replace(p,'    snprintf(g_http_user, sizeof(g_http_user), "%s", user ? user : "");','    if((user && *user && !lsc_user_valid(user)) || (pass && *pass && !lsc_pass_valid(pass)) || (!!(user&&*user)!=!!(pass&&*pass))) return -1;\n    snprintf(g_http_user, sizeof(g_http_user), "%s", user ? user : "");')
p=Path("src/main.c")
replace(p,'    G.boot_time = time(NULL);',r'''    /* Read-only CLI introspection must work without hardware or CONFIG. */
    if(argc==2 && (!strcmp(argv[1],"--version") || !strcmp(argv[1],"-v"))){
        fprintf(stderr,"ipcd " IPCD_VERSION "\n");return 0;
    }
    if(argc==2 && (!strcmp(argv[1],"--help") || !strcmp(argv[1],"-h"))){
        usage(argv[0]);return 0;
    }
    G.boot_time = time(NULL);''')
replace(p,'    ipcd_cfg_load(&g_capture_cfg);','    if(ipcd_cfg_load(&g_capture_cfg)!=0){fprintf(stderr,"[cfg] invalid or unavailable credentials/configuration\\n");return 1;}')
p=Path("include/ipcd.h")
replace(p,'#define IPCD_VERSION "0.3.0-lsc-ota10-hardware"','#define IPCD_VERSION "0.3.0-lsc-ota11-auth"')
p=out/"hardware-https.c"
replace(p,'#include "mbedtls/platform_util.h"','#include "mbedtls/platform_util.h"\n#include "credentials.h"')
s=p.read_text()
a=s.index('static const char *u_chars=');b=s.index('static int authorized(',a)
s=s[:a]+'''static int credentials(char u[33],char p[65]){
    return lsc_credentials_read(PROFILE,u,p)==1?0:-1;
}
'''+s[b:]
p.write_text(s)
p=out/"hardware-main.c"
replace(p,'#include <string.h>','#define _GNU_SOURCE\n#include <string.h>\n#include "credentials.h"')
replace(p,'    if(argc>1&&!strcmp(argv[1],"--hardware-https"))','    if(argc==3&&!strcmp(argv[1],"--check-credentials")){\n        char user[33],pass[65];int rc=lsc_credentials_read(argv[2],user,pass);\n        lsc_erase(user,sizeof(user));lsc_erase(pass,sizeof(pass));return rc<0?1:0;\n    }\n    if(argc>1&&!strcmp(argv[1],"--hardware-https"))')
p=out/"test-integration.py"
replace(p,'    print("PASS HTTPS authentication, origin, exact commands, PTZ gate, dispatch")',r'''
    # Password policy shared with media and supervisor. No secrets from real users.
    for password in ["Ab#=?!", ' Ab#=é " \\ ', "áéíóúñ", "🙂🙂🙂🙂🙂🙂", "X"*64]:
        profile.write_text("http_user=fixture\nhttp_pass="+password+"\n",encoding="utf-8")
        profile.chmod(0o600)
        assert subprocess.run([str(exe),"--check-credentials",str(profile)]).returncode==0
        h2={"Authorization":"Basic "+base64.b64encode(("fixture:"+password).encode("utf-8")).decode()}
        assert req("GET","/api/status",headers=h2)[0]==200,password
    for password in ["12345","áéíóú","X"*65,"abc\tdef"]:
        profile.write_text("http_user=fixture\nhttp_pass="+password+"\n",encoding="utf-8")
        assert subprocess.run([str(exe),"--check-credentials",str(profile)]).returncode!=0
        assert req("GET","/api/status",headers={"Authorization":auth})[0]==503
    profile.write_bytes(b"http_user=fixture\nhttp_pass=abcdef\x00z\n")
    assert subprocess.run([str(exe),"--check-credentials",str(profile)]).returncode!=0
    profile.write_text("http_user=fixture\nhttp_pass=abcdef\nhttp_pass=abcdef\n")
    assert subprocess.run([str(exe),"--check-credentials",str(profile)]).returncode!=0
    profile.write_text("http_user = fixture\nhttp_pass = fixture-password-123\n")
    assert req("GET","/api/status",headers={"Authorization":auth})[0]==200
    print("PASS HTTPS authentication, origin, exact commands, PTZ gate, dispatch")
    print("PASS UTF-8 passwords, punctuation, spaces, minimum length, legacy format, invalid configuration")''')
shutil.copyfile(src/"media-supervisor.sh",out/"media-supervisor.sh")
