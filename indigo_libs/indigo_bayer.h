// Copyright (C) 2026 INDIGO initiative
// All rights reserved.
//
// You can use this software under the terms of 'INDIGO Astronomy
// open-source license' (see LICENSE.md).
//
// THIS SOFTWARE IS PROVIDED BY THE AUTHORS 'AS IS' AND ANY EXPRESS
// OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
// WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
// DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE
// GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
// WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
// NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
// SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

// Internal bounds shared by the C preview path and C++ Bayer conversion.
#ifndef INDIGO_BAYER_H
#define INDIGO_BAYER_H

#include <limits.h>
#include <stdbool.h>

// Input samples use at most two bytes. Output uses three bytes and signed indices.
static inline bool bayer_geometry(int width, int height) {
	return width > 0 && height > 0 && width <= INT_MAX / 3 / height;
}

static inline bool bayer_sampling(int width, int height, int sample_by) {
	return bayer_geometry(width, height) && sample_by > 0 && sample_by <= INT_MAX / 2;
}

#endif
