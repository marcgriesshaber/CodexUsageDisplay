// Set METER_PRIVATE_DECODER to this binary for test/private-github-wire.test.mjs.
#include "meter_private_header.h"
#include "meter_github.h"
int main(int argc, char **argv) {
    if (argc != 5 || !meter_private_open(argv[1], argv[2], argv[3], argv[4])) return 1;
    if (!strcmp(argv[4], "github")) {
        char copy[384];
        if (strlen(argv[1]) >= sizeof(copy)) return 2;
        strcpy(copy, argv[1]);
        uint32_t seq;
        meter_github_t view;
        if (!meter_github_parse(copy, &seq, &view) || !view.authenticated || seq || *view.code) return 3;
    }
    fputs(argv[1], stdout);
    return 0;
}
