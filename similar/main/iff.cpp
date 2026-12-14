/*
 * Portions of this file are copyright Rebirth contributors and licensed as
 * described in COPYING.txt.
 * Portions of this file are copyright Parallax Software and licensed
 * according to the Parallax license below.
 * See COPYING.txt for license details.

THE COMPUTER CODE CONTAINED HEREIN IS THE SOLE PROPERTY OF PARALLAX
SOFTWARE CORPORATION ("PARALLAX").  PARALLAX, IN DISTRIBUTING THE CODE TO
END-USERS, AND SUBJECT TO ALL OF THE TERMS AND CONDITIONS HEREIN, GRANTS A
ROYALTY-FREE, PERPETUAL LICENSE TO SUCH END-USERS FOR USE BY SUCH END-USERS
IN USING, DISPLAYING,  AND CREATING DERIVATIVE WORKS THEREOF, SO LONG AS
SUCH USE, DISPLAY OR CREATION IS FOR NON-COMMERCIAL, ROYALTY OR REVENUE
FREE PURPOSES.  IN NO EVENT SHALL THE END-USER USE THE COMPUTER CODE
CONTAINED HEREIN FOR REVENUE-BEARING PURPOSES.  THE END-USER UNDERSTANDS
AND AGREES TO THE TERMS HEREIN AND ACCEPTS THE SAME BY USE OF THIS FILE.
COPYRIGHT 1993-1999 PARALLAX SOFTWARE CORPORATION.  ALL RIGHTS RESERVED.
*/

/*
 *
 * Routines for reading and writing IFF files
 *
 */


#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "u_mem.h"
#include "iff.h"
#include "dxxerror.h"
#include "makesig.h"
#include "physfsx.h"
#include "gr.h"

#include "dxxsconf.h"
#include "d_underlying_value.h"
#include "compiler-range_for.h"
#include "partial_range.h"
#include <memory>

//Internal constants and structures for this library

//Type values for bitmaps
#define TYPE_PBM		bm_mode::linear
#define TYPE_ILBM		bm_mode::ilbm

//Compression types
#define cmpNone	0
#define cmpByteRun1	1

//Masking types
#define mskNone	0
#define mskHasMask	1
#define mskHasTransparentColor 2

namespace {

//structure of the header in the file
struct iff_bitmap_header : prohibit_void_ptr<>
{
	short w,h;						//width and height of this bitmap
	short x,y;						//generally unused
	short transparentcolor;		//which color is transparent (if any)
	short pagewidth,pageheight; //width & height of source screen
	bm_mode type;						//see types above
	sbyte nplanes;              //number of planes (8 for 256 color image)
	sbyte masking,compression;  //see constants above
	sbyte xaspect,yaspect;      //aspect ratio (usually 5/6)
	palette_array_t palette;		//the palette for this bitmap
	short row_size;				//offset to next row
	RAIIdmem<uint8_t[]> raw_data;				//ptr to array of data
};

}

ubyte iff_transparent_color;
ubyte iff_has_transparency;	// 0=no transparency, 1=iff_transparent_color is valid

#define form_sig MAKE_SIG('F','O','R','M')
#define ilbm_sig MAKE_SIG('I','L','B','M')
#define body_sig MAKE_SIG('B','O','D','Y')
#define pbm_sig  MAKE_SIG('P','B','M',' ')
#define bmhd_sig MAKE_SIG('B','M','H','D')
#define anhd_sig MAKE_SIG('A','N','H','D')
#define cmap_sig MAKE_SIG('C','M','A','P')
#define anim_sig MAKE_SIG('A','N','I','M')
#define dlta_sig MAKE_SIG('D','L','T','A')

namespace {

static int32_t get_sig(PHYSFS_File *f)
{
	int s;
	PHYSFS_readSBE32(f, &s);
	return s;
}


[[nodiscard]]
static iff_status_code parse_bmhd(const NamedPHYSFS_File ifile, iff_bitmap_header *const bmheader)
{
	PHYSFS_readSBE16(ifile, &bmheader->w);
	PHYSFS_readSBE16(ifile, &bmheader->h);
	PHYSFS_readSBE16(ifile, &bmheader->x);
	PHYSFS_readSBE16(ifile, &bmheader->y);
	
	bmheader->nplanes = PHYSFSX_readByte(ifile);
	bmheader->masking = PHYSFSX_readByte(ifile);
	bmheader->compression = PHYSFSX_readByte(ifile);
	PHYSFSX_skipBytes<1>(ifile);		/* skip pad */
	
	PHYSFS_readSBE16(ifile, &bmheader->transparentcolor);
	bmheader->xaspect = PHYSFSX_readByte(ifile);
	bmheader->yaspect = PHYSFSX_readByte(ifile);
	
	PHYSFS_readSBE16(ifile, &bmheader->pagewidth);
	PHYSFS_readSBE16(ifile, &bmheader->pageheight);

	iff_transparent_color = bmheader->transparentcolor;

	iff_has_transparency = 0;

	if (bmheader->masking == mskHasTransparentColor)
		iff_has_transparency = 1;

	else if (bmheader->masking != mskNone && bmheader->masking != mskHasMask)
		return iff_status_code::unknown_mask;

//  debug("w,h=%d,%d x,y=%d,%d\n",w,h,x,y);
//  debug("nplanes=%d, masking=%d ,compression=%d, transcolor=%d\n",nplanes,masking,compression,transparentcolor);

	return iff_status_code::no_error;
}

}

//  the buffer pointed to by raw_data is stuffed with a pointer to decompressed pixel data
namespace dsx {

namespace {

[[nodiscard]]
static iff_status_code parse_body(PHYSFS_File *ifile,long len,iff_bitmap_header *bmheader)
{
	auto p = bmheader->raw_data.get();
	int width,depth;
	signed char n;
	int nn,wid_cnt,end_cnt,plane;
	unsigned char *data_end;
	int end_pos;
        #ifndef NDEBUG
	int row_count{0};
        #endif

        width=0;
        depth=0;

	end_pos = PHYSFS_tell(ifile) + len;
	if (len&1)
		end_pos++;

	if (bmheader->type == TYPE_PBM) {
		width=bmheader->w;
		depth=1;
	} else if (bmheader->type == TYPE_ILBM) {
		width = (bmheader->w+7)/8;
		depth=bmheader->nplanes;
	}

	end_cnt = (width&1)?-1:0;

	data_end = p + width*bmheader->h*depth;

	if (bmheader->compression == cmpNone) {        /* no compression */
		int y;

		for (y=bmheader->h;y;y--) {
			PHYSFSX_readBytes(ifile, p, width * depth);
			p += bmheader->w;

			if (bmheader->masking == mskHasMask)
				PHYSFSX_fseek(ifile, width, SEEK_CUR);				//skip mask!

			if (bmheader->w & 1) PHYSFSX_fgetc(ifile);
		}

		//cnt = len - bmheader->h * ((bmheader->w+1)&~1);

	}
	else if (bmheader->compression == cmpByteRun1)
		for (wid_cnt=width,plane=0; PHYSFS_tell(ifile) < end_pos && p<data_end;) {
			unsigned char c;

			if (wid_cnt == end_cnt) {
				wid_cnt = width;
				plane++;
				if ((bmheader->masking == mskHasMask && plane==depth+1) ||
				    (bmheader->masking != mskHasMask && plane==depth))
					plane=0;
			}

			Assert(wid_cnt > end_cnt);

			n=PHYSFSX_fgetc(ifile);

			if (n >= 0) {                       // copy next n+1 bytes from source, they are not compressed
				nn = static_cast<int>(n)+1;
				wid_cnt -= nn;
				if (wid_cnt==-1) {--nn; Assert(width&1);}
				if (plane==depth)	//masking row
					PHYSFSX_fseek(ifile, nn, SEEK_CUR);
				else
				{
					PHYSFSX_readBytes(ifile, p, nn);
					p += nn;
				}
				if (wid_cnt==-1) PHYSFSX_fseek(ifile, 1, SEEK_CUR);
			}
			else if (n>=-127) {             // next -n + 1 bytes are following byte
				c=PHYSFSX_fgetc(ifile);
				const int negative_n = -n;
				nn = negative_n + 1;
				wid_cnt -= nn;
				if (wid_cnt==-1) {--nn; Assert(width&1);}
				if (plane!=depth)	//not masking row
					{memset(p,c,nn); p+=nn;}
			}

			#ifndef NDEBUG
			if ((p - bmheader->raw_data.get()) % width == 0)
					row_count++;

			Assert((p - bmheader->raw_data.get()) - (width*row_count) < width);
			#endif

		}

#if DXX_BUILD_DESCENT == 1
	if (bmheader->masking==mskHasMask && p==data_end && PHYSFS_tell(ifile)==end_pos-2)		//I don't know why...
		PHYSFSX_fseek(ifile, 1, SEEK_CUR);		//...but if I do this it works

	if (p==data_end && PHYSFS_tell(ifile)==end_pos-1)		//must be a pad byte
		//ignore = PHYSFSX_fgetc(ifile);		//get pad byte
		PHYSFSX_fseek(ifile, 1, SEEK_CUR);
	else
		if (PHYSFS_tell(ifile)!=end_pos || p!=data_end) {
//			debug("IFF Error: p=%x, data_end=%x, cnt=%d\n",p,data_end,cnt);
			return iff_status_code::corrupt;
		}
#elif DXX_BUILD_DESCENT == 2
	if (p!=data_end)				//if we don't have the whole bitmap...
		return iff_status_code::corrupt;		//...the give an error

	//Pretend we read the whole chuck, because if we didn't, it's because
	//we didn't read the last mask like or the last rle record for padding
	//or whatever and it's not important, because we check to make sure
	//we got the while bitmap, and that's what really counts.
#endif

	return iff_status_code::no_error;
}
}
}

namespace {
//modify passed bitmap

[[nodiscard]]
static iff_status_code parse_delta(const NamedPHYSFS_File ifile, long len, iff_bitmap_header *const bmheader)
{
	auto p = bmheader->raw_data.get();
	long chunk_end = PHYSFS_tell(ifile) + len;

	PHYSFSX_fseek(ifile, 4, SEEK_CUR);		//longword, seems to be equal to 4.  Don't know what it is

	for (int y=0;y<bmheader->h;y++) {
		ubyte n_items;
		int cnt = bmheader->w;
		ubyte code;

		n_items = PHYSFSX_readU8(ifile);

		while (n_items--) {

			code = PHYSFSX_readU8(ifile);

			if (code==0) {				//repeat
				ubyte rep,val;

				rep = PHYSFSX_readU8(ifile);
				val = PHYSFSX_readU8(ifile);

				cnt -= rep;
				if (cnt==-1)
					rep--;
				while (rep--)
					*p++ = val;
			}
			else if (code > 0x80) {	//skip
				cnt -= (code-0x80);
				p += (code-0x80);
				if (cnt==-1)
					p--;
			}
			else {						//literal
				cnt -= code;
				if (cnt==-1)
					code--;

				while (code--)
					*p++ = PHYSFSX_readU8(ifile);

				if (cnt==-1)
					PHYSFSX_skipBytes<1>(ifile);
			}

		}

		if (cnt == -1) {
			if (!bmheader->w)
				return iff_status_code::corrupt;
		}
		else if (cnt)
			return iff_status_code::corrupt;
	}

	if (PHYSFS_tell(ifile) == chunk_end-1)		//pad
		PHYSFSX_fseek(ifile, 1, SEEK_CUR);

	if (PHYSFS_tell(ifile) != chunk_end)
		return iff_status_code::corrupt;
	else
		return iff_status_code::no_error;
}

//  the buffer pointed to by raw_data is stuffed with a pointer to bitplane pixel data
static void skip_chunk(PHYSFS_File *ifile,long len)
{
	int ilen;
	ilen = (len+1) & ~1;

	PHYSFSX_fseek(ifile,ilen,SEEK_CUR);
}

//read an ILBM or PBM file
// Pass pointer to opened file, and to empty bitmap_header structure, and form length
[[nodiscard]]
static iff_status_code iff_parse_ilbm_pbm(const NamedPHYSFS_File ifile, long form_type, iff_bitmap_header *bmheader, int form_len, grs_bitmap *prev_bm)
{
	int sig,len;
	long start_pos,end_pos;

	start_pos = PHYSFS_tell(ifile);
	end_pos = start_pos-4+form_len;

			if (form_type == pbm_sig)
				bmheader->type = TYPE_PBM;
			else
				bmheader->type = TYPE_ILBM;

			while ((PHYSFS_tell(ifile) < end_pos) && (sig=get_sig(ifile)) != EOF) {

				PHYSFS_readSBE32(ifile, &len);

				switch (sig) {

					case bmhd_sig: {
						int save_w=bmheader->w,save_h=bmheader->h;

						if (const auto ret{parse_bmhd(ifile, bmheader)}; ret != iff_status_code::no_error)
							return ret;

						if (bmheader->raw_data) {

							if (save_w != bmheader->w  ||  save_h != bmheader->h)
								return iff_status_code::bm_mismatch;

						}
						else {
							MALLOC(bmheader->raw_data, uint8_t[], bmheader->w * bmheader->h);
							if (!bmheader->raw_data)
								return iff_status_code::no_mem;
						}

						break;

					}

					case anhd_sig:

						if (!prev_bm)
							return iff_status_code::corrupt;

						bmheader->w = prev_bm->bm_w;
						bmheader->h = prev_bm->bm_h;
						bmheader->type = prev_bm->get_type();

						MALLOC(bmheader->raw_data, uint8_t[], bmheader->w * bmheader->h);

						memcpy(bmheader->raw_data.get(), prev_bm->bm_data, bmheader->w * bmheader->h);
						skip_chunk(ifile,len);

						break;

					case cmap_sig:
					{
						unsigned ncolors=(len/3);

						range_for (auto &p, partial_range(bmheader->palette, ncolors))
						{
							p.r = static_cast<unsigned char>(PHYSFSX_fgetc(ifile)) >> 2;
							p.g = static_cast<unsigned char>(PHYSFSX_fgetc(ifile)) >> 2;
							p.b = static_cast<unsigned char>(PHYSFSX_fgetc(ifile)) >> 2;
						}
						if (len & 1) PHYSFSX_fgetc(ifile);

						break;
					}

					case body_sig:
					{
						if (const auto r{parse_body(ifile,len,bmheader)}; r != iff_status_code::no_error)
							return r;
						break;
					}
					case dlta_sig:
					{
						if (const auto r{parse_delta(ifile,len,bmheader)}; r != iff_status_code::no_error)
							return r;
						break;
					}
					default:
						skip_chunk(ifile,len);
						break;
				}
			}

	if (PHYSFS_tell(ifile) != start_pos-4+form_len)
		return iff_status_code::corrupt;

	return iff_status_code::no_error;    /* ok! */
}

//convert an ILBM file to a PBM file
[[nodiscard]]
static iff_status_code convert_ilbm_to_pbm(iff_bitmap_header *bmheader)
{
	int x,p;
	int bytes_per_row,byteofs;
	ubyte checkmask,newbyte,setbit;

	RAIIdmem<uint8_t[]> new_data;
	MALLOC(new_data, uint8_t[], bmheader->w * bmheader->h);
	if (new_data == nullptr)
		return iff_status_code::no_mem;

	auto destptr = new_data.get();

	bytes_per_row = 2*((bmheader->w+15)/16);

	for (int y=0;y<bmheader->h;y++) {

		const auto rowptr = reinterpret_cast<int8_t *>(&bmheader->raw_data[y * bytes_per_row * bmheader->nplanes]);

		for (x=0,checkmask=0x80;x<bmheader->w;x++) {

			byteofs = x >> 3;

			for (p=newbyte=0,setbit=1;p<bmheader->nplanes;p++) {

				if (rowptr[bytes_per_row * p + byteofs] & checkmask)
					newbyte |= setbit;

				setbit <<= 1;
			}

			*destptr++ = newbyte;

			if ((checkmask >>= 1) == 0) checkmask=0x80;
		}

	}

	bmheader->raw_data = std::move(new_data);

	bmheader->type = TYPE_PBM;
	return iff_status_code::no_error;
}

}

#define INDEX_TO_15BPP(i) (static_cast<short>((((palptr[(i)].r/2)&31)<<10)+(((palptr[(i)].g/2)&31)<<5)+((palptr[(i)].b/2 )&31)))

namespace dsx {

namespace {

static iff_status_code convert_rgb15(grs_bitmap &bm,iff_bitmap_header &bmheader)
{
	palette_array_t::iterator palptr = begin(bmheader.palette);

#if DXX_BUILD_DESCENT == 1
	for (int y=0; y < bm.bm_h; y++) {
		for (int x=0; x < bmheader.w; x++)
			gr_bm_pixel(*grd_curcanv, bm, x, y, INDEX_TO_15BPP(bm.get_bitmap_data()[y * bmheader.w + x]));
	}
#elif DXX_BUILD_DESCENT == 2
	uint16_t *new_data;
	MALLOC(new_data, ushort, bm.bm_w * bm.bm_h * 2);
	if (new_data == nullptr)
		return iff_status_code::no_mem;

	unsigned newptr{0};
	for (int y=0; y < bm.bm_h; y++) {

		for (int x=0; x < bmheader.w; x++)
			new_data[newptr++] = INDEX_TO_15BPP(bm.get_bitmap_data()[y * bmheader.w + x]);

	}

	d_free(bm.bm_mdata);				//get rid of old-style data
	bm.bm_mdata = reinterpret_cast<uint8_t *>(new_data);			//..and point to new data

	bm.bm_rowsize *= 2;				//two bytes per row
#endif
	return iff_status_code::no_error;

}

}

}

namespace {

//copy an iff header structure to a grs_bitmap structure
static void copy_iff_to_grs(grs_bitmap &bm,iff_bitmap_header &bmheader)
{
	gr_init_bitmap(bm, bmheader.type, 0, 0, bmheader.w, bmheader.h, bmheader.w, bmheader.raw_data.release());
}

//if bm->bm_data is set, use it (making sure w & h are correct), else
//allocate the memory
[[nodiscard]]
static iff_status_code iff_parse_bitmap(const NamedPHYSFS_File ifile, grs_bitmap &bm, const bm_mode bitmap_type, palette_array_t *const palette, grs_bitmap *const prev_bm)
{
	iff_bitmap_header bmheader;
	int sig,form_len;
	long form_type;

		bmheader.w=bmheader.h=0;

	sig=get_sig(ifile);

	if (sig != form_sig) {
		return iff_status_code::not_iff;
	}

	PHYSFS_readSBE32(ifile, &form_len);

	form_type = get_sig(ifile);

	if (form_type == anim_sig)
		return iff_status_code::form_anim;
	else if ((form_type == pbm_sig) || (form_type == ilbm_sig))
	{
		if (const auto ret{iff_parse_ilbm_pbm(ifile, form_type, &bmheader, form_len, prev_bm)}; ret != iff_status_code::no_error)
		{		//got an error parsing
			return ret;
		}
	}
	else
		return iff_status_code::unknown_form;

	//If IFF file is ILBM, convert to PPB
	if (bmheader.type == TYPE_ILBM) {
		if (const auto ret{convert_ilbm_to_pbm(&bmheader)}; ret != iff_status_code::no_error)
			return ret;
	}

	//Copy data from iff_bitmap_header structure into grs_bitmap structure

	copy_iff_to_grs(bm,bmheader);

	if (palette)
		*palette = bmheader.palette;

	//Now do post-process if required

	if (bitmap_type == bm_mode::rgb15) {
		return convert_rgb15(bm, bmheader);
	}
	return iff_status_code::no_error;
}

}

//returns error codes - see IFF.H.  see GR.H for bitmap_type
iff_status_code iff_read_bitmap(const char *const ifilename, grs_bitmap &bm, palette_array_t *const palette)
{
	auto ifile = PHYSFSX_openReadBuffered(ifilename).first;
	if (!ifile)
		return iff_status_code::no_file;

	assert(bm.bm_data == nullptr);
	return iff_parse_bitmap(ifile, bm, bm_mode::linear, palette, nullptr);
}



//read in many brushes.  fills in array of pointers, and n_bitmaps.
//returns iff error codes
iff_read_result iff_read_animbrush(const char *ifilename)
{
	iff_read_result result;
	int sig,form_len;
	long form_type;

	auto ifile = PHYSFSX_openReadBuffered(ifilename).first;
	if (!ifile)
	{
		result.status = iff_status_code::no_file;
		return result;
	}

	sig=get_sig(ifile);
	PHYSFS_readSBE32(ifile, &form_len);

	if (sig != form_sig) {
		result.status = iff_status_code::not_iff;
		return result;
	}

	form_type = get_sig(ifile);

	if ((form_type == pbm_sig) || (form_type == ilbm_sig))
		result.status = iff_status_code::form_bitmap;
	else if (form_type == anim_sig) {
		int anim_end = PHYSFS_tell(ifile) + form_len - 4;

		while (PHYSFS_tell(ifile) < anim_end && result.n_bitmaps < result.bm.size()) {
			const auto n_bitmaps = result.n_bitmaps;
			auto &n = result.bm[n_bitmaps];
			n = std::make_unique<grs_main_bitmap>();
			grs_bitmap *const prev_bm = n_bitmaps > 0 ? result.bm[n_bitmaps - 1].get() : nullptr;

			/* iff_parse_bitmap needs a bm_mode, but only to test
			 * whether to do RGB conversion.  Historically, anim files
			 * do not require RGB conversion, so pass a mode that skips
			 * the conversion.
			 */
			if (const auto ret{iff_parse_bitmap(ifile, *n.get(), bm_mode::linear, n_bitmaps > 0 ? nullptr : &result.palette, prev_bm)}; ret != iff_status_code::no_error)
			{
				result.status = ret;
				return result;
			}
			++result.n_bitmaps;
		}

		if (PHYSFS_tell(ifile) < anim_end)	//ran out of room
			result.status = iff_status_code::too_many_bms;
	}
	else
		result.status = iff_status_code::unknown_form;
	return result;
}

//text for error messges
constexpr char error_messages[] = {
	"No error.\0"
	"Not enough mem for loading or processing bitmap.\0"
	"IFF file has unknown FORM type.\0"
	"Not an IFF file.\0"
	"Cannot open file.\0"
	"Tried to save invalid type, like bm_mode::rgb15.\0"
	"Bad data in file.\0"
	"ANIM file cannot be loaded with normal bitmap loader.\0"
	"Normal bitmap file cannot be loaded with anim loader.\0"
	"Array not big enough on anim brush read.\0"
	"Unknown mask type in bitmap header.\0"
	"Error reading file.\0"
};


//function to return pointer to error message
const char *iff_errormsg(const iff_status_code status)
{
	auto error_number{underlying_value(status)};
	const char *p{error_messages};
	while (error_number--) {
		if (!p) return NULL;
		p += strlen(p)+1;
	}
	return p;

}


