#include <string.h>
int mqtt_main(int,char **);
int hardware_https_main(int,char **);
int main(int argc,char **argv){
    if(argc>1&&!strcmp(argv[1],"--hardware-https"))return hardware_https_main(argc-1,argv+1);
    return mqtt_main(argc,argv);
}
