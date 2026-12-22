import { makeBook } from './foliate-js/view.js'
import { FootnoteHandler } from './foliate-js/footnotes.js'
import { Overlayer } from './foliate-js/overlayer.js'

const COVER_TOKEN = 'omaread:cover'

const HIGHLIGHT_COLORS = {
    yellow: '#f5c542',
    green: '#4caf7d',
    blue: '#5b9bd5',
    pink: '#e06c9f',
}

const LINE_SPACING_VALUES = {
    tight: 1.35,
    normal: 1.6,
    wide: 1.9,
}

const MARGIN_PRESETS = {
    narrow: { margin: '24px', gap: '4%', maxInlineSize: '840px' },
    normal: { margin: '44px', gap: '7%', maxInlineSize: '700px' },
    wide: { margin: '72px', gap: '11%', maxInlineSize: '580px' },
}

const FONT_STACKS = {
    serif: 'Literata, "Source Serif 4", "Noto Serif", Georgia, "Liberation Serif", serif',
    sans: 'Inter, "Noto Sans", system-ui, -apple-system, sans-serif',
    mono: '"JetBrains Mono", "Fira Code", "Noto Sans Mono", monospace',
    dyslexic: '"OpenDyslexic", sans-serif',
}

const OPENDYSLEXIC_FONT_FACE = `
    @font-face {
        font-family: "OpenDyslexic";
        src: url("omaread://app/fonts/opendyslexic-regular.woff2") format("woff2");
        font-weight: 400;
        font-style: normal;
        font-display: swap;
    }
    @font-face {
        font-family: "OpenDyslexic";
        src: url("omaread://app/fonts/opendyslexic-bold.woff2") format("woff2");
        font-weight: 700;
        font-style: normal;
        font-display: swap;
    }
    @font-face {
        font-family: "OpenDyslexic";
        src: url("omaread://app/fonts/opendyslexic-italic.woff2") format("woff2");
        font-weight: 400;
        font-style: italic;
        font-display: swap;
    }
    @font-face {
        font-family: "OpenDyslexic";
        src: url("omaread://app/fonts/opendyslexic-bold-italic.woff2") format("woff2");
        font-weight: 700;
        font-style: italic;
        font-display: swap;
    }
`

let backend = null
let view = null
let activeSearchId = 0
let lastWheelTime = 0
let coverObjectUrl = null
let showingCover = false
let lastTotalLocations = 0
let activeTransition = null
let suppressingRelocate = false
let highlightsByCfi = new Map()
let selectionTimer = null
let hasActiveSelection = false

let currentStyle = {
    background: '#121212',
    foreground: '#e5e5e5',
    accent: '#ffd60a',
    selection: '#2a2a2a',
    light: false,
    fontSize: 19,
    lineSpacing: 'normal',
    margins: 'normal',
    fontFamily: 'serif',
    paginated: true,
    pageColumns: 2,
    pageTransition: 'none',
    justify: true,
}

const coverPage = document.getElementById('cover-page')
const coverImage = document.getElementById('cover-image')
const footnotePopup = document.getElementById('footnote-popup')
const footnoteHandler = new FootnoteHandler()

const closeFootnote = () => {
    footnotePopup.classList.remove('open')
    footnotePopup.replaceChildren()
}

const notifySelectionCleared = () => {
    if (selectionTimer) {
        clearTimeout(selectionTimer)
        selectionTimer = null
    }
    if (hasActiveSelection) {
        hasActiveSelection = false
        backend?.onSelectionCleared()
    }
}

const clearSelection = () => {
    try { view?.deselect() } catch {}
    notifySelectionCleared()
}

const createSVG = tag => document.createElementNS('http://www.w3.org/2000/svg', tag)

const normalizeHighlightRects = (rawRects, vertical) => {
    const filtered = []
    for (const r of rawRects) {
        if (!r || r.width <= 0.5 || r.height <= 0.5) continue
        filtered.push({
            left: r.left,
            top: r.top,
            right: r.left + r.width,
            bottom: r.top + r.height,
            width: r.width,
            height: r.height,
        })
    }
    if (filtered.length <= 1) return filtered

    // Drop any container/block rect that strictly encloses another rect
    // (Chromium's Range.getClientRects includes full <p> block boxes on
    // multi-paragraph selections alongside the inner text line rects).
    const leaf = filtered.filter((a, i) => {
        const areaA = a.width * a.height
        for (let j = 0; j < filtered.length; j++) {
            if (i === j) continue
            const b = filtered[j]
            const areaB = b.width * b.height
            if (areaA > areaB + 4
                && a.left <= b.left + 2 && a.right >= b.right - 2
                && a.top <= b.top + 2 && a.bottom >= b.bottom - 2) {
                return false
            }
        }
        return true
    })

    // Merge touching/overlapping inline rects on the same line so books that
    // wrap sentences in <span>s draw one seamless highlight per line.
    const sorted = leaf.slice().sort((a, b) =>
        vertical
            ? (Math.abs(a.left - b.left) > 3 ? a.left - b.left : a.top - b.top)
            : (Math.abs(a.top - b.top) > 3 ? a.top - b.top : a.left - b.left)
    )
    const merged = []
    for (const r of sorted) {
        const prev = merged[merged.length - 1]
        if (prev) {
            if (!vertical
                && Math.abs(prev.top - r.top) <= 3
                && Math.abs(prev.bottom - r.bottom) <= 3
                && r.left <= prev.right + 2) {
                prev.left = Math.min(prev.left, r.left)
                prev.right = Math.max(prev.right, r.right)
                prev.top = Math.min(prev.top, r.top)
                prev.bottom = Math.max(prev.bottom, r.bottom)
                prev.width = prev.right - prev.left
                prev.height = prev.bottom - prev.top
                continue
            }
            if (vertical
                && Math.abs(prev.left - r.left) <= 3
                && Math.abs(prev.right - r.right) <= 3
                && r.top <= prev.bottom + 2) {
                prev.left = Math.min(prev.left, r.left)
                prev.right = Math.max(prev.right, r.right)
                prev.top = Math.min(prev.top, r.top)
                prev.bottom = Math.max(prev.bottom, r.bottom)
                prev.width = prev.right - prev.left
                prev.height = prev.bottom - prev.top
                continue
            }
        }
        merged.push({ ...r })
    }
    return merged
}

const collectTextRects = (range, fallbackRects) => {
    if (!range) return Array.from(fallbackRects ?? [])
    try {
        if (range.startContainer === range.endContainer
            && range.startContainer.nodeType === Node.TEXT_NODE) {
            return Array.from(range.getClientRects())
        }
        const root = range.commonAncestorContainer
        const doc = root.ownerDocument || root
        const walker = doc.createTreeWalker(root, NodeFilter.SHOW_TEXT)
        const sub = doc.createRange()
        const out = []
        let node
        while ((node = walker.nextNode())) {
            const len = node.length
            if (len === 0) continue
            if (range.comparePoint(node, len) < 0) continue
            if (range.comparePoint(node, 0) > 0) continue
            const start = node === range.startContainer ? range.startOffset : 0
            const end = node === range.endContainer ? range.endOffset : len
            if (end <= start) continue
            sub.setStart(node, start)
            sub.setEnd(node, end)
            for (const r of sub.getClientRects()) {
                if (r.width > 0.5 && r.height > 0.5)
                    out.push(r)
            }
        }
        if (out.length > 0) return out
    } catch {}
    return Array.from(fallbackRects ?? [])
}

const drawHighlight = (rects, options = {}) => {
    const color = HIGHLIGHT_COLORS[options.color] ?? HIGHLIGHT_COLORS.yellow
    const fillOpacity = currentStyle.light ? '0.34' : '0.28'
    const vertical = options.writingMode === 'vertical-rl' || options.writingMode === 'vertical-lr'
    const cleanRects = normalizeHighlightRects(collectTextRects(options.range, rects), vertical)

    const root = createSVG('g')
    // Apply opacity at the <g> level so touching/overlapping line rects
    // composite as one flat layer and never double-blend.
    const fillGroup = createSVG('g')
    fillGroup.setAttribute('fill', color)
    fillGroup.setAttribute('opacity', fillOpacity)
    root.append(fillGroup)

    let noteGroup = null
    if (options.hasNote) {
        noteGroup = createSVG('g')
        noteGroup.setAttribute('fill', color)
        noteGroup.setAttribute('opacity', '0.92')
        root.append(noteGroup)
    }

    for (const { left, top, width, height } of cleanRects) {
        const rect = createSVG('rect')
        rect.setAttribute('x', left)
        rect.setAttribute('y', top)
        rect.setAttribute('width', width)
        rect.setAttribute('height', height)
        rect.setAttribute('rx', '2')
        fillGroup.append(rect)
        if (noteGroup) {
            const bar = createSVG('rect')
            if (vertical) {
                bar.setAttribute('x', left + width - 2)
                bar.setAttribute('y', top)
                bar.setAttribute('width', '2')
                bar.setAttribute('height', height)
            } else {
                bar.setAttribute('x', left)
                bar.setAttribute('y', top + height - 2)
                bar.setAttribute('width', width)
                bar.setAttribute('height', '2')
                bar.setAttribute('rx', '1')
            }
            noteGroup.append(bar)
        }
    }
    return root
}

const rangeToViewportBox = (range, doc) => {
    const fallback = { x: window.innerWidth / 2, y: window.innerHeight / 3, width: 0, height: 0 }
    if (!range) return fallback
    const frame = doc?.defaultView?.frameElement
    const frameRect = frame ? frame.getBoundingClientRect() : { left: 0, top: 0 }
    const vw = window.innerWidth
    const vh = window.innerHeight
    const rawRects = Array.from(range.getClientRects?.() ?? [])
        .filter(r => r.width > 0 && r.height > 0)
        .map(r => ({
            left: frameRect.left + r.left,
            top: frameRect.top + r.top,
            right: frameRect.left + r.right,
            bottom: frameRect.top + r.bottom,
        }))
    const visible = rawRects.filter(r => r.right > 0 && r.left < vw && r.bottom > 0 && r.top < vh)
    const list = visible.length ? visible : rawRects
    if (!list.length) {
        const b = range.getBoundingClientRect?.()
        if (!b) return fallback
        return {
            x: frameRect.left + b.left,
            y: frameRect.top + b.top,
            width: b.width,
            height: b.height,
        }
    }
    let minL = Infinity, minT = Infinity, maxR = -Infinity, maxB = -Infinity
    for (const r of list) {
        if (r.left < minL) minL = r.left
        if (r.top < minT) minT = r.top
        if (r.right > maxR) maxR = r.right
        if (r.bottom > maxB) maxB = r.bottom
    }
    // If a selection spans both columns of a two-page spread, anchor cleanly
    // to its first visible line instead of floating over the empty gutter.
    if (maxR - minL > vw * 0.55) {
        const first = list[0]
        return {
            x: first.left,
            y: first.top,
            width: first.right - first.left,
            height: first.bottom - first.top,
        }
    }
    return { x: minL, y: minT, width: maxR - minL, height: maxB - minT }
}

const parseHighlightsList = highlightsInput => {
    const map = new Map()
    let list = highlightsInput
    if (typeof highlightsInput === 'string') {
        try { list = JSON.parse(highlightsInput) } catch { list = [] }
    }
    if (!Array.isArray(list)) return map
    for (const item of list) {
        if (!item?.cfi) continue
        map.set(item.cfi, {
            cfi: item.cfi,
            color: item.color || 'yellow',
            note: item.note || '',
        })
    }
    return map
}

const applySectionHighlights = index => {
    if (!view || highlightsByCfi.size === 0) return
    for (const hl of highlightsByCfi.values()) {
        try {
            const resolved = view.resolveNavigation(hl.cfi)
            if (resolved?.index === index) {
                view.addAnnotation({
                    value: hl.cfi,
                    color: hl.color,
                    hasNote: Boolean(hl.note && hl.note.trim().length > 0),
                }).catch(() => {})
            }
        } catch {}
    }
}

const redrawLoadedHighlights = () => {
    const contents = view?.renderer?.getContents?.() ?? []
    for (const item of contents) {
        if (typeof item?.index === 'number')
            applySectionHighlights(item.index)
    }
}

const setHighlights = highlightsInput => {
    const nextMap = parseHighlightsList(highlightsInput)
    if (view) {
        for (const cfi of highlightsByCfi.keys()) {
            if (!nextMap.has(cfi))
                view.deleteAnnotation({ value: cfi }).catch(() => {})
        }
        for (const [cfi, hl] of nextMap.entries()) {
            const prev = highlightsByCfi.get(cfi)
            const prevHasNote = Boolean(prev?.note && prev.note.trim().length > 0)
            const nextHasNote = Boolean(hl.note && hl.note.trim().length > 0)
            if (!prev || prev.color !== hl.color || prevHasNote !== nextHasNote) {
                view.addAnnotation({
                    value: cfi,
                    color: hl.color,
                    hasNote: nextHasNote,
                }).catch(() => {})
            }
        }
    }
    highlightsByCfi = nextMap
}

const reportSelection = (doc, index) => {
    selectionTimer = null
    if (!view || showingCover) return
    const sel = doc?.defaultView?.getSelection?.()
    if (!sel || sel.isCollapsed || sel.rangeCount === 0) {
        notifySelectionCleared()
        return
    }
    const text = sel.toString().replace(/\s+/g, ' ').trim()
    if (!text) {
        notifySelectionCleared()
        return
    }
    try {
        const range = sel.getRangeAt(0)
        const cfi = view.getCFI(index, range)
        if (!cfi) return
        const info = view.getProgressOf?.(index, range)
        const chapter = info?.tocItem?.label?.trim() || view.lastLocation?.tocItem?.label?.trim() || ''
        const fraction = typeof view.lastLocation?.fraction === 'number' ? view.lastLocation.fraction : 0
        const box = rangeToViewportBox(range, doc)
        hasActiveSelection = true
        backend?.onTextSelected(cfi, text, chapter, fraction, box.x, box.y, box.width, box.height)
    } catch (err) {
        console.error(err)
    }
}

footnoteHandler.addEventListener('render', e => {
    const { view: fnView } = e.detail
    const docs = fnView.renderer?.getContents?.() ?? []
    footnotePopup.replaceChildren()
    if (docs.length > 0 && docs[0].doc?.body) {
        footnotePopup.innerHTML = docs[0].doc.body.innerHTML
        footnotePopup.classList.add('open')
    }
})

document.addEventListener('click', e => {
    if (footnotePopup.classList.contains('open') && !footnotePopup.contains(e.target))
        closeFootnote()
})

const formatLanguageMap = x => {
    if (!x) return ''
    if (typeof x === 'string') return x
    const keys = Object.keys(x)
    return keys.length ? x[keys[0]] : ''
}

const formatContributor = contributor => {
    if (!contributor) return ''
    const one = c => typeof c === 'string' ? c : formatLanguageMap(c?.name)
    if (Array.isArray(contributor))
        return contributor.map(one).filter(Boolean).join(', ')
    return one(contributor)
}

const flattenToc = (items, depth = 0, out = []) => {
    if (!Array.isArray(items)) return out
    for (const item of items) {
        out.push({
            label: (item.label ?? '').trim(),
            href: item.href ?? '',
            depth,
        })
        if (item.subitems?.length)
            flattenToc(item.subitems, depth + 1, out)
    }
    return out
}

const clearCover = () => {
    showingCover = false
    coverPage.classList.remove('visible')
    coverImage.removeAttribute('src')
    if (coverObjectUrl) {
        URL.revokeObjectURL(coverObjectUrl)
        coverObjectUrl = null
    }
}

const delay = ms => new Promise(resolve => setTimeout(resolve, ms))

// Runs a page mutation inside Chromium's View Transitions API so the old page
// snapshot stays frozen until the new page (or new chapter) finishes rendering,
// then animates between the real old and new GPU textures with zero flicker.
const runWithTransition = async (direction, mutate) => {
    const mode = currentStyle.pageTransition || 'none'
    if (mode === 'none' || !currentStyle.paginated || typeof document.startViewTransition !== 'function') {
        await mutate()
        return
    }

    if (activeTransition) {
        try { activeTransition.skipTransition() } catch {}
        activeTransition = null
    }

    const visualForward = view?.book?.dir === 'rtl' ? direction < 0 : direction >= 0
    const isTwoPageSpread = currentStyle.pageColumns === 2 && window.innerWidth > window.innerHeight && !showingCover
    document.documentElement.dataset.transition = mode
    document.documentElement.dataset.dir = visualForward ? 'forward' : 'backward'
    document.documentElement.dataset.spread = isTwoPageSpread ? '2' : '1'
    if (mode === 'curl') {
        // Match the curl-crease skew angle to the 12% horizontal clip-path diagonal.
        const angleRad = Math.atan((0.12 * window.innerWidth) / Math.max(1, window.innerHeight))
        const angleDeg = (angleRad * 180 / Math.PI) * (visualForward ? -1 : 1)
        document.documentElement.style.setProperty('--curl-angle', `${angleDeg.toFixed(2)}deg`)
    }

    // Never await requestAnimationFrame inside startViewTransition's callback:
    // Chromium freezes frame rendering until the callback resolves, which would
    // stall the transition until Chromium's timeout.
    const transition = document.startViewTransition(async () => {
        suppressingRelocate = true
        try {
            await mutate()
        } finally {
            suppressingRelocate = false
        }
        if (!showingCover && view?.lastLocation)
            reportRelocate(view.lastLocation)
    })
    activeTransition = transition
    transition.finished.finally(() => {
        if (activeTransition === transition) {
            activeTransition = null
            delete document.documentElement.dataset.transition
            delete document.documentElement.dataset.dir
            delete document.documentElement.dataset.spread
        }
    })
    await transition.updateCallbackDone.catch(() => {})
}

// Turns one page via foliate-paginator and resolves as soon as the destination
// page (including a newly loaded chapter) has rendered—without waiting for
// paginator.js's trailing 100ms throttle delay.
const turnPaginatorPage = direction => {
    const renderer = view?.renderer
    if (!renderer) return Promise.resolve()

    const beforeIndex = renderer.getContents?.()?.[0]?.index
    const crossesSection = direction > 0
        ? (renderer.page >= renderer.pages - 2)
        : (renderer.page <= 1)

    return new Promise(resolve => {
        let settled = false
        const finish = () => {
            if (settled) return
            settled = true
            renderer.removeEventListener('relocate', onRelocate)
            clearTimeout(timer)
            resolve()
        }
        const onRelocate = ({ detail }) => {
            if (!crossesSection) {
                finish()
                return
            }
            // Crossing a chapter boundary first emits a transient 'page' relocate
            // on the old section's blank margin; wait for the new section's render.
            if (detail?.index !== beforeIndex)
                delay(16).then(finish)
        }
        renderer.addEventListener('relocate', onRelocate)
        const timer = setTimeout(finish, 450)
        const turnPromise = direction > 0 ? view.next() : view.prev()
        Promise.resolve(turnPromise).then(finish, finish)
    })
}

const reportRelocate = detail => {
    if (!detail) return
    const fraction = typeof detail.fraction === 'number' && !Number.isNaN(detail.fraction)
        ? detail.fraction : 0
    const chapterLabel = detail.tocItem?.label?.trim() ?? ''
    if (detail.location?.total)
        lastTotalLocations = detail.location.total
    const locationLabel = detail.pageItem?.label
        ? `Page ${detail.pageItem.label}`
        : (detail.location?.current != null && detail.location?.total
            ? `${Math.min(detail.location.current + 1, detail.location.total)} / ${detail.location.total}`
            : '')
    backend?.onRelocate(
        detail.cfi ?? '',
        fraction,
        chapterLabel,
        locationLabel,
        Boolean(view?.history?.canGoBack),
        Boolean(view?.history?.canGoForward),
    )
}

const showCoverPage = () => {
    if (!coverObjectUrl) return false
    closeFootnote()
    showingCover = true
    coverPage.classList.add('visible')
    const locationLabel = lastTotalLocations > 0 ? `0 / ${lastTotalLocations}` : '0'
    backend?.onRelocate(
        COVER_TOKEN,
        0,
        '',
        locationLabel,
        Boolean(view?.history?.canGoBack),
        Boolean(view?.history?.canGoForward),
    )
    return true
}

const hideCoverPage = (notify = true) => {
    if (!showingCover) return
    showingCover = false
    coverPage.classList.remove('visible')
    if (notify && view?.lastLocation)
        reportRelocate(view.lastLocation)
}

const isCoverSection = (book, section) => {
    if (!section?.id) return false
    const idLower = section.id.toLowerCase()
    const coverLandmark = book.landmarks?.find(m => m.type?.includes('cover'))?.href
    if (coverLandmark && section.id === coverLandmark.split('#')[0])
        return true
    const coverGuide = book.resources?.guide?.find(ref => ref.type?.includes('cover'))?.href
    if (coverGuide && section.id === coverGuide.split('#')[0])
        return true
    const fileName = idLower.split('/').pop() ?? idLower
    return /(^|[-_])cover([-_.]|$)/.test(fileName)
}

const buildReaderCSS = s => {
    const family = FONT_STACKS[s.fontFamily] ?? FONT_STACKS.serif
    const lineHeight = LINE_SPACING_VALUES[s.lineSpacing] ?? LINE_SPACING_VALUES.normal
    const fontFace = s.fontFamily === 'dyslexic' ? OPENDYSLEXIC_FONT_FACE : ''
    return `
        @namespace epub "http://www.idpf.org/2007/ops";
        ${fontFace}
        :root {
            color-scheme: ${s.light ? 'light' : 'dark'};
        }
        html, body {
            background: ${s.background} !important;
            color: ${s.foreground} !important;
            font-family: ${family} !important;
            font-size: ${s.fontSize}px !important;
            line-height: ${lineHeight} !important;
        }
        /* Override publisher font declarations on divs, sections, spans, and
           classed paragraphs while preserving monospace code blocks. */
        body *:not(pre):not(code):not(kbd):not(samp):not(tt) {
            font-family: ${family} !important;
        }
        p, li, blockquote, dd, div {
            color: inherit !important;
            background-color: transparent !important;
        }
        p, li, blockquote, dd {
            line-height: ${lineHeight} !important;
            text-align: ${s.justify ? 'justify' : 'start'};
            hyphens: auto;
            -webkit-hyphens: auto;
            -webkit-hyphenate-limit-before: 3;
            -webkit-hyphenate-limit-after: 2;
            -webkit-hyphenate-limit-lines: 2;
            orphans: 2;
            widows: 2;
        }
        h1, h2, h3, h4, h5, h6 {
            color: inherit !important;
            line-height: 1.25 !important;
            break-after: avoid;
        }
        a, a:link, a:visited {
            color: ${s.accent} !important;
        }
        ::selection {
            background: ${s.selection} !important;
        }
        img, svg, figure {
            max-width: 100% !important;
            height: auto;
        }
        pre, code {
            font-family: ${FONT_STACKS.mono} !important;
            white-space: pre-wrap !important;
        }
        [align="left"] { text-align: left !important; }
        [align="right"] { text-align: right !important; }
        [align="center"] { text-align: center !important; }
        [align="justify"] { text-align: justify !important; }
        aside[epub|type~="endnote"],
        aside[epub|type~="footnote"],
        aside[epub|type~="note"],
        aside[epub|type~="rearnote"] {
            display: none;
        }
    `
}

const applyRootColors = s => {
    const root = document.documentElement.style
    root.setProperty('--bg', s.background)
    root.setProperty('--fg', s.foreground)
    root.setProperty('--accent', s.accent)
    root.setProperty('--selection', s.selection)
    root.setProperty('--curl-back', s.light ? '#f2f3f7' : '#242222')
    root.setProperty('--curl-crest', s.light ? '#ffffff' : '#3a3737')
    root.setProperty('--curl-edge', s.light ? '#d5d8e2' : '#4a4646')
    root.setProperty('--curl-shadow', s.light ? 'rgba(0, 0, 0, 0.16)' : 'rgba(0, 0, 0, 0.54)')
    root.setProperty('--spine-shadow', s.light ? 'rgba(0, 0, 0, 0.12)' : 'rgba(0, 0, 0, 0.34)')
}

const applyViewSettings = () => {
    applyRootColors(currentStyle)
    if (!view?.renderer) return
    if (!view.isFixedLayout) {
        const marginPreset = MARGIN_PRESETS[currentStyle.margins] ?? MARGIN_PRESETS.normal
        view.renderer.setAttribute('flow', currentStyle.paginated ? 'paginated' : 'scrolled')
        // Keep foliate-paginator's internal scroll animation off: View
        // Transitions animate both intra-chapter and inter-chapter turns cleanly.
        view.renderer.removeAttribute('animated')
        view.renderer.setAttribute('max-column-count', String(currentStyle.pageColumns === 1 ? 1 : 2))
        view.renderer.setAttribute('gap', marginPreset.gap)
        view.renderer.setAttribute('margin', marginPreset.margin)
        view.renderer.setAttribute('max-block-size', '1440px')
        // Set max-inline-size last because paginator.js triggers render() on it.
        view.renderer.setAttribute('max-inline-size', marginPreset.maxInlineSize)
        view.renderer.setStyles?.(buildReaderCSS(currentStyle))
    }
}

const FORWARDED_KEYS = new Set([
    'ArrowLeft', 'ArrowRight', 'PageUp', 'PageDown',
    ' ', 'Escape', '?', '/', '+', '=', '-', '0', '[', ']',
    'h', 'j', 'k', 'l', 'q', 't', 'b', 'n', 'm', 'c', 'f', 'a',
    'H', 'J', 'K', 'L', 'Q', 'T', 'B', 'N', 'M', 'C', 'F', 'A',
])

const handleKeydown = event => {
    if (event.altKey || event.metaKey) return
    if (event.key === 'Escape' && hasActiveSelection) {
        event.preventDefault()
        clearSelection()
        return
    }
    if (footnotePopup.classList.contains('open') && event.key === 'Escape') {
        event.preventDefault()
        closeFootnote()
        return
    }
    const tag = event.target?.tagName
    if (tag === 'INPUT' || tag === 'TEXTAREA' || event.target?.isContentEditable) return

    if (event.ctrlKey && (event.key === 'f' || event.key === 'F' || event.key === 'o' || event.key === 'O'
        || event.key === 'q' || event.key === 'Q' || event.key === '+' || event.key === '=' || event.key === '-' || event.key === '0')) {
        event.preventDefault()
        backend?.onReaderKey(event.key, true, event.shiftKey)
        return
    }

    if (event.shiftKey && (event.key === 'ArrowLeft' || event.key === 'ArrowRight'
        || event.key === 'Home' || event.key === 'End'))
        return

    if (!event.ctrlKey && FORWARDED_KEYS.has(event.key)) {
        event.preventDefault()
        backend?.onReaderKey(event.key, false, event.shiftKey)
    }
}

const handleWheel = event => {
    if (!view) return
    if (!showingCover && (!currentStyle.paginated || view.isFixedLayout)) return
    const now = performance.now()
    if (now - lastWheelTime < 140) return
    const delta = Math.abs(event.deltaX) > Math.abs(event.deltaY) ? event.deltaX : event.deltaY
    if (Math.abs(delta) < 12) return
    event.preventDefault()
    lastWheelTime = now
    if (delta > 0) navigate('next')
    else navigate('prev')
}

document.addEventListener('keydown', handleKeydown)
document.addEventListener('wheel', handleWheel, { passive: false })

const openBook = async (url, lastLocation, initialHighlightsJson) => {
    closeFootnote()
    notifySelectionCleared()
    clearCover()
    highlightsByCfi = parseHighlightsList(initialHighlightsJson)
    lastTotalLocations = 0
    activeSearchId++
    if (activeTransition) {
        try { activeTransition.skipTransition() } catch {}
        activeTransition = null
    }
    if (view) {
        view.close()
        view.remove()
        view = null
    }
    try {
        const book = await makeBook(url)
        const coverBlob = await Promise.resolve(book.getCover?.()).catch(() => null)
        if (coverBlob) {
            coverObjectUrl = URL.createObjectURL(coverBlob)
            coverImage.src = coverObjectUrl
            // Skip a duplicate cover page in the spine when we render the
            // dedicated full-bleed cover as page 0.
            if (book.sections?.length > 1 && isCoverSection(book, book.sections[0]))
                book.sections[0].linear = 'no'
        }

        const wantCover = Boolean(coverObjectUrl) && (!lastLocation || lastLocation === COVER_TOKEN)
        const resumeLocation = lastLocation && lastLocation !== COVER_TOKEN ? lastLocation : undefined

        view = document.createElement('foliate-view')
        document.body.append(view)

        view.addEventListener('load', ({ detail: { doc, index } }) => {
            doc.addEventListener('keydown', handleKeydown)
            doc.addEventListener('wheel', handleWheel, { passive: false })
            doc.addEventListener('mousedown', () => {
                notifySelectionCleared()
            })
            doc.addEventListener('mouseup', () => {
                if (selectionTimer) clearTimeout(selectionTimer)
                selectionTimer = setTimeout(() => reportSelection(doc, index), 15)
            })
            doc.addEventListener('keyup', event => {
                if (event.shiftKey || event.key === 'Shift' || event.key.startsWith('Arrow')) {
                    if (selectionTimer) clearTimeout(selectionTimer)
                    selectionTimer = setTimeout(() => reportSelection(doc, index), 15)
                }
            })
            doc.addEventListener('click', () => {
                if (footnotePopup.classList.contains('open'))
                    closeFootnote()
            })
        })

        view.addEventListener('draw-annotation', ({ detail: { draw, annotation, doc, range } }) => {
            const writingMode = doc?.documentElement
                ? getComputedStyle(doc.documentElement).writingMode : ''
            draw(drawHighlight, {
                color: annotation.color,
                hasNote: Boolean(annotation.hasNote),
                writingMode,
                range,
            })
        })

        view.addEventListener('create-overlay', ({ detail: { index } }) => {
            queueMicrotask(() => applySectionHighlights(index))
        })

        view.addEventListener('show-annotation', ({ detail: { value, range } }) => {
            const doc = range?.startContainer?.ownerDocument
            const sel = doc?.defaultView?.getSelection?.()
            if (sel && !sel.isCollapsed && sel.toString().trim().length > 0)
                return
            const box = rangeToViewportBox(range, doc)
            notifySelectionCleared()
            backend?.onHighlightActivated(value, box.x, box.y, box.width, box.height)
        })

        view.addEventListener('relocate', ({ detail }) => {
            if (detail?.location?.total)
                lastTotalLocations = detail.location.total
            if (!showingCover && !suppressingRelocate)
                reportRelocate(detail)
        })

        view.addEventListener('link', e => {
            if (footnoteHandler.handle(view.book, e))
                e.preventDefault()
        })

        await view.open(book)
        book.transformTarget?.addEventListener('data', ({ detail }) => {
            detail.data = Promise.resolve(detail.data).catch(err => {
                console.error(err)
                return ''
            })
        })

        applyViewSettings()
        if (wantCover)
            showCoverPage()

        await view.init({ lastLocation: resumeLocation, showTextStart: false })

        if (wantCover)
            showCoverPage()

        const title = formatLanguageMap(book.metadata?.title) || ''
        const author = formatContributor(book.metadata?.author) || ''
        const toc = flattenToc(book.toc)
        if (coverObjectUrl) {
            if (toc.length && toc[0].label.toLowerCase() === 'cover')
                toc[0].href = COVER_TOKEN
            else
                toc.unshift({ label: 'Cover', href: COVER_TOKEN, depth: 0 })
        }
        backend?.onBookLoaded(title, author, JSON.stringify(toc))
    } catch (err) {
        console.error(err)
        backend?.onBookError(err?.message || String(err))
    }
}

const closeBook = () => {
    closeFootnote()
    notifySelectionCleared()
    clearCover()
    highlightsByCfi.clear()
    lastTotalLocations = 0
    activeSearchId++
    if (activeTransition) {
        try { activeTransition.skipTransition() } catch {}
        activeTransition = null
    }
    if (view) {
        view.close()
        view.remove()
        view = null
    }
}

const navigate = async action => {
    if (!view) return
    closeFootnote()
    notifySelectionCleared()
    const isRtl = view.book?.dir === 'rtl'
    const normalized = action === 'left' ? (isRtl ? 'next' : 'prev')
        : action === 'right' ? (isRtl ? 'prev' : 'next')
        : action

    if (showingCover) {
        if (normalized === 'next')
            await runWithTransition(1, () => { hideCoverPage(true) })
        return
    }

    const atBookStart = Boolean(view.renderer?.atStart)
        && (currentStyle.paginated || (view.renderer?.start ?? 0) <= 2)
    if (normalized === 'prev' && coverObjectUrl && atBookStart) {
        await runWithTransition(-1, () => { showCoverPage() })
        return
    }

    if (normalized === 'next') {
        if (view.renderer?.atEnd) return
        await runWithTransition(1, () => turnPaginatorPage(1))
    } else if (normalized === 'prev') {
        if (atBookStart) return
        await runWithTransition(-1, () => turnPaginatorPage(-1))
    } else if (normalized === 'back') {
        view.history.back()
    } else if (normalized === 'forward') {
        view.history.forward()
    }
}

const goTo = target => {
    if (!view || !target) return
    closeFootnote()
    notifySelectionCleared()
    if (target === COVER_TOKEN) {
        showCoverPage()
        return
    }
    hideCoverPage(false)
    view.goTo(target).catch(err => console.error(err))
}

const goToFraction = frac => {
    if (!view) return
    closeFootnote()
    notifySelectionCleared()
    if (coverObjectUrl && frac <= 0.0001) {
        showCoverPage()
        return
    }
    hideCoverPage(false)
    view.goToFraction(frac).catch(err => console.error(err))
}

const updateStyle = style => {
    const lightChanged = style.light !== undefined && style.light !== currentStyle.light
    currentStyle = { ...currentStyle, ...style }
    notifySelectionCleared()
    applyViewSettings()
    if (lightChanged)
        redrawLoadedHighlights()
}

const search = async query => {
    if (!view) return
    const id = ++activeSearchId
    if (!query || !query.trim()) {
        view.clearSearch()
        backend?.onSearchResultBatch('[]', true)
        return
    }
    const collected = []
    try {
        for await (const result of view.search({
            query: query.trim(),
            draw: Overlayer.highlight,
            drawOptions: { color: currentStyle.accent },
        })) {
            if (id !== activeSearchId) return
            if (result === 'done') {
                backend?.onSearchResultBatch(JSON.stringify(collected), true)
                return
            }
            if (result.subitems) {
                for (const item of result.subitems) {
                    const ex = item.excerpt
                    const text = ex
                        ? `${ex.pre ?? ''}${ex.match ?? ''}${ex.post ?? ''}`.replace(/\s+/g, ' ').trim()
                        : ''
                    collected.push({
                        cfi: item.cfi,
                        label: result.label || '',
                        excerpt: text,
                    })
                    if (collected.length >= 200) break
                }
                backend?.onSearchResultBatch(JSON.stringify(collected), false)
                if (collected.length >= 200) {
                    backend?.onSearchResultBatch(JSON.stringify(collected), true)
                    return
                }
            }
        }
    } catch (err) {
        console.error(err)
        if (id === activeSearchId)
            backend?.onSearchResultBatch(JSON.stringify(collected), true)
    }
}

const clearSearch = () => {
    activeSearchId++
    view?.clearSearch()
}

window.omaread = {
    openBook,
    closeBook,
    navigate,
    goTo,
    goToFraction,
    updateStyle,
    search,
    clearSearch,
    setHighlights,
    clearSelection,
}

const initChannel = () => {
    if (typeof QWebChannel === 'undefined' || !window.qt?.webChannelTransport) {
        setTimeout(initChannel, 20)
        return
    }
    new QWebChannel(window.qt.webChannelTransport, channel => {
        backend = channel.objects.backend
        backend?.onReaderReady()
    })
}

initChannel()
