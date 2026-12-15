/* host: pkcount <film or playlist>: each stream's packets, in ffprobe's form ("codec,count" a line in stream order),
 * read by the very FFmpeg demuxer.library is built from (an HLS playlist through its segments) */
#include <stdio.h>
#include <libavformat/avformat.h>

int main(int argc, char **argv)
{
    AVFormatContext *ctx = NULL;
    if (argc < 2 || avformat_open_input(&ctx, argv[1], NULL, NULL) < 0)
        return 1;
    if (avformat_find_stream_info(ctx, NULL) < 0)
        return 2;
    long *counts = av_calloc(ctx->nb_streams ? ctx->nb_streams : 1, sizeof(*counts));
    AVPacket *packet = av_packet_alloc();
    if (counts == NULL || packet == NULL)
        return 3;
    while (av_read_frame(ctx, packet) >= 0)
    {
        if ((unsigned)packet->stream_index < ctx->nb_streams)
            counts[packet->stream_index]++;
        av_packet_unref(packet);
    }
    for (unsigned i = 0; i < ctx->nb_streams; i++)
        printf("%s,%ld\n", avcodec_get_name(ctx->streams[i]->codecpar->codec_id), counts[i]);
    return 0;
}
