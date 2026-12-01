// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.util.AttributeSet;

import androidx.recyclerview.widget.RecyclerView;

/** A list whose content dissolves at the top edge and runs on under the glass dock below. */
public final class TopFadeRecyclerView extends RecyclerView {
    public TopFadeRecyclerView(Context context, AttributeSet attrs) {
        super(context, attrs);
    }

    @Override
    protected float getBottomFadingEdgeStrength() {
        return 0f;
    }
}
