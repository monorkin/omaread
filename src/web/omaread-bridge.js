import { makeBook } from './foliate-js/view.js'
import { FootnoteHandler } from './foliate-js/footnotes.js'
import { Overlayer } from './foliate-js/overlayer.js'

const COVER_TOKEN = 'omaread:cover'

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
    'ArrowLeft', 'ArrowRight', 'PageUp', 'PageDown', 'Home', 'End',
    ' ', 'Escape', '?', '/', '+', '=', '-', '0', '[', ']',
    'h', 'j', 'k', 'l', 'q', 't', 'b', 'm', 'c', 'f', 'a', 'g',
    'H', 'J', 'K', 'L', 'Q', 'T', 'B', 'M', 'C', 'F', 'A', 'G',
])

const handleKeydown = event => {
    if (event.altKey || event.metaKey) return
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

const openBook = async (url, lastLocation) => {
    closeFootnote()
    clearCover()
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

        view.addEventListener('load', ({ detail: { doc } }) => {
            doc.addEventListener('keydown', handleKeydown)
            doc.addEventListener('wheel', handleWheel, { passive: false })
            doc.addEventListener('click', () => {
                if (footnotePopup.classList.contains('open'))
                    closeFootnote()
            })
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
    clearCover()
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
    if (coverObjectUrl && frac <= 0.0001) {
        showCoverPage()
        return
    }
    hideCoverPage(false)
    view.goToFraction(frac).catch(err => console.error(err))
}

const updateStyle = style => {
    currentStyle = { ...currentStyle, ...style }
    applyViewSettings()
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
