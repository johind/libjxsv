#include <jxsv/jxsv.h>

int main()
{
    jxsv_payload_header header = {1, 0, 0, 0, 0, 0, 0};
    jxsv_media_parameters parameters = {};
    return header.transmission_mode == 1u && parameters.present == 0u ? 0 : 1;
}
