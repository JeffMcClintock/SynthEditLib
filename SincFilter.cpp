#include "SincFilter.h"

// Don't messs with this without confirming that it auto vectorises, on MSVC and on Apple clang (arm64 and x86-64).
//
// Both loops are plain dot products. The compiler may only vectorise a float sum if it is allowed to reorder the
// additions: /fp:fast on MSVC, -fassociative-math on clang. Without that they compile to scalar code.
//
// The previous form kept four running sums (sum[0]..sum[3], four taps per iteration). MSVC turned that into one
// mulps/addps per four taps, but Apple clang vectorised across iterations instead and de-interleaved every load
// (ld4 on arm64, a string of shuffles on x86-64): the FIR oversampling filters cost 1.4x - 1.9x more on an M1.

float SincFilter::ProcessIISingle_pt2(const float* __restrict pSignal, const float* __restrict pCoefs_f, int todo, int histSize, int numCoefs) const
{
	// Operate on as many as we can up to end of buffer (but no more than num coefs)
	float sum = 0.0f;
	for (int i = 0; i < todo; ++i)
	{
		sum += pSignal[i] * pCoefs_f[i];
	}

	// Process any leftover from start of hist buffer. (wrap).
	pSignal += todo - (histSize - sseCount);
	pCoefs_f += todo;
	const int remain = numCoefs - todo;

	float sumWrapped = 0.0f;
	for (int i = 0; i < remain; ++i)
	{
		sumWrapped += pSignal[i] * pCoefs_f[i];
	}

	return sum + sumWrapped;
}

// Same as calling ProcessIISingle() 'count' times, without the per-sample call overhead (matters for short filters).
void SincFilter::ProcessBlock(float* __restrict out, int count, int oversampleFactor)
{
	const int histSize = (int)hist_.size();
	const int numCoefs = coefs->activeCoefs_;
	const float* pCoefs_f = coefs->coefs_ + coefs->firstCoef_;

	for (int k = 0; k < count; ++k)
	{
		int start = readIndex_ + coefs->firstCoef_;
		if (start >= histSize)
		{
			start -= histSize - sseCount;
		}

		const int todo = (std::min)(numCoefs, histSize - start) & 0xfffffffc;

		readIndex_ += oversampleFactor;
		if (readIndex_ >= histSize)
		{
			readIndex_ -= histSize - sseCount;
		}

		out[k] = ProcessIISingle_pt2(&(hist_[start]), pCoefs_f, todo, histSize, numCoefs);
	}
}

