/* SPDX-License-Identifier: MPL-2.0 */
/*
 * libraries/demuxer.h - demuxer.library: takes a film apart into its streams and packets.
 *
 * The library opens a file (Matroska, MP4/MOV, MPEG-TS, MPEG-PS, AVI), says what streams it holds
 * and hands out their packets in file order, each stream's in the order it is decoded.  It decodes
 * nothing: video packets go to videocodec.library, audio packets to audiocodec.library, subtitle
 * packets to whoever draws them.
 *
 *   source = DMX_OpenTags(DMXA_FileName, name, DMXA_ErrorPtr, &error, TAG_DONE);
 *   DMX_GetInfo(source, &info);                 // info.Size set first, as in every structure here
 *   DMX_GetStream(source, n, &stream);          // n below info.Streams
 *   DMX_SelectStreams(source, mask);            // the streams whose packets are wanted
 *   while (DMX_ReadPacket(source, &packet) == 0)
 *   {
 *       ...                                     // packet.Stream says whose it is
 *       DMX_ReleasePacket(source, &packet);
 *   }
 *   DMX_Close(source);
 *
 * A film or a radio can also come over HTTP or HTTPS (DMXA_URL).  The library fetches it in a
 * process of its own, which needs a TCP/IP stack (bsdsocket.library 4) and AmiSSL 6.1 or later.
 * Two kinds of playlist lead to one:
 *
 * - An HLS playlist (.m3u8) lists the pieces of one film, and is opened as that film, by its
 *   address or as a file.  It may offer the film in several sizes and bit rates, its variants.
 *   One of them plays: the one the caller's DMXA_VariantHook chooses, else the one with the
 *   highest bandwidth.
 * - Any other playlist (.pls, M3U) lists films or radios of their own: the link to a radio often
 *   answers with one, and so does a list of TV channels.  The library opens the first entry that
 *   it can.  A caller with a list of its own to put the entries in gets the playlist's text
 *   instead (DMXA_PlaylistText).
 *
 * The rules
 *
 * - A caller is a Process: the library reads through dos.library in its context.  One source
 *   belongs to one task at a time, but for the four calls the last rule names.
 * - Every structure starts with Size, which the caller sets to its sizeof().  The library fills no
 *   more than that and reads nothing past it.
 * - Calls return 0 or a DMXERR_*.
 * - Times are VCTime, microseconds, as videocodec.library's: a packet's time goes to a decoder as
 *   it is.  VC_TIME_UNKNOWN stands where the file does not say.
 * - Times count from the film's start: its first packet's is about 0, whatever the file's own
 *   times start at.  DMX_Seek() and the chapters count the same way.
 * - The times of a live source always run on.  A server's own times may jump, as when its encoder
 *   was restarted or an advertisement put in.  When a packet's time is more than 10 s from where
 *   it was expected, or earlier than the stream's packet before, the library shifts the times of
 *   this packet and all after it by the difference.  It does not do so for a source that can be
 *   moved in, as DMX_Seek() goes by the file's times.
 * - A packet's Data belongs to the library until DMX_ReleasePacket(); several may be held at once.
 *   A stream's Extradata stays until DMX_Close().
 * - H.264 and H.265 packets are Annex-B byte streams whatever the file holds, and the stream's
 *   Extradata is its parameter sets the same way: what videocodec.library takes.
 * - Every video packet holds whole pictures: MPEG-4 Part 2's packed B-pictures come unpacked, a
 *   picture a packet, and MPEG-1 and MPEG-2 in transport and programme streams are cut into
 *   pictures.
 * - Every video packet's Pts is when its picture is shown, also where the file says it only for
 *   some pictures (MPEG streams) or gives the decode order's (AVI's frame numbers).  For this,
 *   MPEG-1, MPEG-2 and MPEG-4 Part 2 packets are held until the next reference picture is read.
 *   They then come a few at a time, later than the file has them beside the other streams'.
 * - A source on the network can make a call wait: DMX_OpenTagList(), DMX_ReadPacket() and
 *   DMX_Seek().  So can a file that is an HLS playlist and names addresses.  One of the caller's
 *   break signals (DMXA_BreakSignals) ends the wait; it is cleared, and the call returns
 *   DMXERR_BREAK.  Reads after that return DMXERR_BREAK too, until a DMX_Seek(), as the read may
 *   have stopped in the middle of a packet.
 * - When the network or the disk fails, DMX_ReadPacket() still gives the packets that had come, and
 *   then returns DMXERR_NETWORK or DMXERR_FILE.  DMXERR_FORMAT is no such failure: the bytes came,
 *   but make no sense.  Many files end so, cut off or with rubbish behind their last packet, so a
 *   player may take it for the film's end.
 * - DMX_Close() of a source on the network returns at once.  The library's process ends when the
 *   call it is in comes back (a name lookup, a slow server).
 * - DMX_GetInfo(), DMX_GetStream() and DMX_GetChapter() answer from what the open found, and
 *   DMX_SelectStreams() takes effect at the next read or move.  None of them waits, not even for a
 *   read that another task has under way, so a player can ask about a source while its reader
 *   waits for the network.
 */
#ifndef LIBRARIES_DEMUXER_H
#define LIBRARIES_DEMUXER_H

#include <exec/types.h>
#include <utility/tagitem.h>
#include <libraries/videocodec.h>
#include <libraries/audiocodec.h>

struct DMXSource; /* an open file; the library's own */

/* Errors */
#define DMXERR_NOMEM (-1)    /* out of memory */
#define DMXERR_FILE (-2)     /* the file did not open or could not be read; IoErr() says why */
#define DMXERR_FORMAT (-3)   /* not a container this library reads; DMX_ReadPacket(): the film is damaged here */
#define DMXERR_BADPARAM (-4) /* a tag or argument was rejected */
#define DMXERR_END (-5)      /* DMX_ReadPacket(): the file's end */
#define DMXERR_SEEK (-6)     /* DMX_Seek(): the file or its handler cannot go there; DMX_OpenTagList(): an MP4 film with its
                                index at the end, which its server or device sends only from the start */
#define DMXERR_INTERNAL (-7) /* the reader gave up inside; the source is good for DMX_Close() only */
#define DMXERR_BREAK (-8)    /* one of the caller's break signals (DMXA_BreakSignals) ended a wait for the network */
#define DMXERR_NETWORK (-9)  /* the network or the server failed; DMXA_DetailPtr gets why (a DMXNE_* or HTTP status) */
#define DMXERR_PLAYLIST (-10) /* the address answered with a playlist, whose text DMXA_PlaylistText got */

/* Why a DMXERR_NETWORK: the HTTP status the server answered (400 to 599), or one of these */
#define DMXNE_HOST (-1)        /* no such host: the name lookup failed */
#define DMXNE_CONNECT (-2)     /* the server refused the connection, or could not be reached */
#define DMXNE_TIMEOUT (-3)     /* no connection within 10 s, or nothing received for 20 s */
#define DMXNE_CLOSED (-4)      /* the connection broke and could not be taken up again */
#define DMXNE_REDIRECTS (-5)   /* more than eight redirects */
#define DMXNE_PROTOCOL (-6)    /* the answer was no HTTP, or the address is not http:// or https:// */
#define DMXNE_AMISSL (-7)      /* no AmiSSL 6.1 or later: no source opens by URL without it */
#define DMXNE_TLS (-8)         /* the TLS handshake failed */
#define DMXNE_CERTIFICATE (-9) /* the server's certificate did not verify (DMXA_TrustAll lets it through) */
#define DMXNE_PLAYLIST (-10)   /* a playlist with nothing in it that opens */
#define DMXNE_STACK (-11)      /* no TCP/IP stack: bsdsocket.library 4 did not open */

/* DMX_OpenTagList() */
#define DMXA_Base (TAG_USER | 0x444D0000UL)
#define DMXA_FileName (DMXA_Base + 1)     /* STRPTR: the file; it or DMXA_URL is required */
#define DMXA_ErrorPtr (DMXA_Base + 2)     /* LONG *: gets the DMXERR_* when the open fails */
#define DMXA_URL (DMXA_Base + 3)          /* STRPTR: http:// or https://, in place of DMXA_FileName; a user and password
                                             in it (http://user:password@host/) go as Basic or Digest authentication */
#define DMXA_BreakSignals (DMXA_Base + 4) /* ULONG: the calling task's signals that end a wait for the network with
                                             DMXERR_BREAK; SIGBREAKF_CTRL_C by default */
#define DMXA_TrustAll (DMXA_Base + 5)     /* BOOL: take a server certificate that does not verify; FALSE by default */
#define DMXA_UserAgent (DMXA_Base + 6)    /* STRPTR: the User-Agent the requests carry; by default the library's name
                                             and version (never "Mozilla": SHOUTcast answers that with its web page) */
#define DMXA_DetailPtr (DMXA_Base + 7)    /* LONG *: gets the reason of each DMXERR_NETWORK, from the open and any later
                                             call; the pointer has to stay good until DMX_Close() */
#define DMXA_VariantHook (DMXA_Base + 8)  /* struct Hook *: chooses the variant of an HLS film to play; called by the
                                             opening task (struct DMXVariantMessage) */
#define DMXA_PlaylistText (DMXA_Base + 9) /* STRPTR *: when the address answers with a playlist that is no HLS, gets its
                                             text, with a NUL at its end: as the server sent it, 128 KB at most, and
                                             the caller's to FreeVec().  The open fails with DMXERR_PLAYLIST then.  In
                                             any other case it gets NULL */

/* What DMXVariant.VideoCodec and .AudioCodec can be besides a VCC_* or ACC_* */
#define DMXV_Unknown 0xFFFFFFFFUL /* the playlist does not name the variant's codecs */
#define DMXV_Other 0xFFFFFFFEUL   /* it names one that has no number here */

/*
 * One variant of an HLS film: one of the sizes and bit rates it comes in, as the playlist describes it.  The playlist
 * that lists the variants is called the master playlist.
 */
struct DMXVariant
{
	ULONG Size;       /* of this structure, as the library fills it */
	ULONG Bandwidth;  /* the highest bit rate, in bits a second */
	ULONG Width;      /* the picture's width in pixels; 0 when the playlist does not say */
	ULONG Height;     /* and its height */
	ULONG FrameRate;  /* in thousandths of a frame a second; 0 when the playlist does not say */
	ULONG VideoCodec; /* VCC_*, VCC_None for sound alone, DMXV_Unknown or DMXV_Other */
	ULONG VideoDepth; /* the video's bits a sample: 8, 10 or 12; 0 when the playlist does not say */
	ULONG AudioCodec; /* ACC_*, ACC_None when the playlist names video alone, DMXV_Unknown or DMXV_Other */
};

/*
 * What DMXA_VariantHook is called with, as its message; its object is NULL.  It returns the number of the variant to
 * play, from 0.  For any other number the library plays the one with the highest Bandwidth.  The structures are only
 * good during the call.
 */
struct DMXVariantMessage
{
	ULONG Size;                   /* of this structure */
	ULONG Count;                  /* how many variants there are: 64 at most, the playlist's first */
	struct DMXVariant **Variants; /* a pointer to each, in the playlist's order; read each only up to its Size */
};

/* What a stream is (DMXStream.Kind) */
#define DMXK_Video 1
#define DMXK_Audio 2
#define DMXK_Subtitle 3
#define DMXK_Other 4 /* attachments, data: listed, never selected by default */

/* Subtitle codecs (DMXStream.Codec of a subtitle stream) */
#define DMXS_None 0
#define DMXS_Text 1    /* plain UTF-8 text a packet (SubRip in Matroska) */
#define DMXS_ASS 2     /* ASS/SSA: the script's head as Extradata, an event line a packet */
#define DMXS_MovText 3 /* MP4 timed text (tx3g) */
#define DMXS_PGS 4     /* Blu-ray bitmap subtitles */
#define DMXS_VobSub 5  /* DVD bitmap subtitles; the palette in Extradata */
#define DMXS_DVB 6     /* DVB bitmap subtitles */

/* DMXStream.Flags */
#define DMXSF_Default (1UL << 0) /* the file marks it as the one to play */
#define DMXSF_Forced (1UL << 1)  /* subtitles for foreign speech only */

#define DMX_NAME_SIZE 32      /* a format's name, with its NUL */
#define DMX_LANGUAGE_SIZE 4   /* an ISO 639-2 code, with its NUL */
#define DMX_TITLE_SIZE 64     /* a stream's or chapter's title, UTF-8, cut to fit, with its NUL */
#define DMX_INFO_TEXT_SIZE 128 /* DMXInfo's Name and Title: UTF-8, cut to fit, with its NUL */
#define DMX_ADDRESS_SIZE 48    /* DMXInfo.Address, an IP address as text, with its NUL */

/* DMXInfo.Flags */
#define DMXIF_Network (1UL << 0) /* the film comes over the network: opened by address (DMXA_URL), or an HLS playlist
                                    in a file that names addresses */
#define DMXIF_Live (1UL << 1)    /* a radio or a TV channel: the server names no end, and it cannot be moved in */

/* The file as a whole (DMX_GetInfo()) */
struct DMXInfo
{
	ULONG Size;                 /* of this structure */
	char Format[DMX_NAME_SIZE]; /* the container's name, FFmpeg's: "matroska,webm", "mpegts", "mpeg", "avi" */
	ULONG Streams;              /* how many streams DMX_GetStream() describes */
	ULONG Chapters;             /* how many chapters DMX_GetChapter() describes */
	VCTime Duration;            /* the whole length, VC_TIME_UNKNOWN when the file does not say */
	ULONG FileSizeHigh;         /* the file's bytes, upper 32 bits; 0 with the low ones when the server does not say,
	                               and for an HLS film, which is in many files */
	ULONG FileSizeLow;          /* and lower */
	BOOL Seekable;              /* DMX_Seek() can work: the file's handler or the server can start anywhere in it; of
	                               HLS films, those that are not live */
	ULONG Flags;                /* DMXIF_* */
	char Name[DMX_INFO_TEXT_SIZE];  /* a radio station's name (ICY's icy-name); empty for none */
	char Title[DMX_INFO_TEXT_SIZE]; /* what plays now: the song a radio names (ICY, an Ogg stream's comments), or the
	                                   film's own title ("artist - title" from its tags); empty for none */
	ULONG TitleCount;               /* how often Title changed since the open */
	ULONG Variants;                 /* how many variants an HLS master playlist offered; 0 for a film without one */
	ULONG Variant;                  /* the number of the one that plays, from 0 in the playlist's order */
	/* how the server was reached, all empty for a file */
	char Server[DMX_INFO_TEXT_SIZE];     /* the name of the server that answered, after any redirects, and its port if
	                                        the address names one; never a user or password */
	char Address[DMX_ADDRESS_SIZE];      /* its IP address */
	char Protocol[DMX_NAME_SIZE];        /* "HTTP/1.1", "HTTP/1.0", or "ICY" (SHOUTcast 1) */
	char Encryption[DMX_INFO_TEXT_SIZE]; /* the TLS version and cipher, such as "TLSv1.3 TLS_CHACHA20_POLY1305_SHA256";
	                                        empty for plain HTTP */
};

/* One stream (DMX_GetStream()) */
struct DMXStream
{
	ULONG Size;                       /* of this structure */
	ULONG Kind;                       /* DMXK_* */
	ULONG Codec;                      /* VCC_* (video), ACC_* (audio) or DMXS_* (subtitles); 0 when it has no number */
	ULONG Tag;                        /* the container's FourCC for the codec (VC_FOURCC()), 0 for none */
	ULONG Flags;                      /* DMXSF_* */
	char Language[DMX_LANGUAGE_SIZE]; /* empty when the file does not say */
	char Title[DMX_TITLE_SIZE];       /* empty when the file does not say */
	CONST_APTR Extradata;             /* the codec's configuration, NULL for none */
	ULONG ExtradataSize;              /* its bytes */
	VCTime Duration;                  /* the stream's length, VC_TIME_UNKNOWN when the file does not say */
	/* video */
	ULONG Width;                 /* the picture's pixels */
	ULONG Height;                /* and rows */
	struct VCRational Par;       /* pixel aspect ratio, 0/0 when the file does not say */
	struct VCRational FrameRate; /* pictures a second, Num 0 when the file does not say */
	ULONG ColorSpace;            /* VCCS_* the container names, VCCS_Unknown when it names none (the stream may) */
	/* audio */
	ULONG SampleRate; /* samples a second; HE-AAC's header can say half of what its decoder makes */
	ULONG Channels;   /* how many */
	ULONG Bits;       /* ACC_PCM: bits a sample; else what the file says, 0 for nothing */
	ULONG PcmFlags;   /* ACC_PCM: ACPCM_*, how the samples are laid out */
	ULONG BlockAlign; /* the bytes of one coded block (ACA_BlockAlign), 0 when the file does not say */
};

/* DMXPacket.Flags */
#define DMXPF_KeyFrame (1UL << 0) /* decoding can start here */
#define DMXPF_Corrupt (1UL << 1)  /* the file's reader found damage in these bytes */
#define DMXPF_InfoChanged (1UL << 2) /* DMXInfo's Title changed with this packet: DMX_GetInfo() has the new one */

/* One packet (DMX_ReadPacket()) */
struct DMXPacket
{
	ULONG Size;      /* of this structure */
	APTR Data;       /* the bytes, the library's until DMX_ReleasePacket() */
	ULONG Length;    /* how many */
	ULONG Stream;    /* the stream's number */
	ULONG Flags;     /* DMXPF_* */
	VCTime Pts;      /* when it is shown or heard */
	VCTime Dts;      /* when it is decoded: no later than Pts, the order packets come in */
	VCTime Duration; /* how long it lasts, VC_TIME_UNKNOWN when the file does not say */
	APTR Private;    /* the library's */
};

/* DMX_Seek() */
#define DMXSEEK_Before 0 /* to the key frame at or before the time, from where playing reaches it; transport and
                            programme streams have no index, so it is looked for, at most 16 s back: in a stream whose
                            key frames are further apart the video starts at the first one after the time */
#define DMXSEEK_After 1  /* to the first key frame at or after it: stepping forward */

/* One chapter (DMX_GetChapter()) */
struct DMXChapter
{
	ULONG Size;                 /* of this structure */
	VCTime Start;               /* where it begins */
	VCTime End;                 /* where it ends */
	char Title[DMX_TITLE_SIZE]; /* empty when the file does not say */
};

#endif /* LIBRARIES_DEMUXER_H */
