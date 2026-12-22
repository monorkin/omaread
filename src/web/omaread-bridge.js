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
const curlSheet = document.getElementById('page-curl-sheet')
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

const cancelAnimations = el => {
    if (!el?.getAnimations) return
    for (const anim of el.getAnimations())
        anim.cancel()
}

// Plays the selected page transition ('none', 'fade', 'swipe', 'curl') on the
// active surface. direction is +1 for forward, -1 for backward.
const playPageTransition = (targetEl, direction, { skipSwipe = false } = {}) => {
    const mode = currentStyle.pageTransition || 'none'
    if (!targetEl || mode === 'none' || !currentStyle.paginated)
        return
    if (mode === 'swipe' && skipSwipe)
        return

    const dir = view?.book?.dir === 'rtl' ? -direction : direction
    cancelAnimations(targetEl)
    cancelAnimations(curlSheet)

    if (mode === 'fade') {
        targetEl.animate(
            [{ opacity: 0.15 }, { opacity: 1 }],
            { duration: 180, easing: 'ease-out' },
        )
        return
    }

    if (mode === 'swipe') {
        const offset = dir >= 0 ? 44 : -44
        targetEl.animate(
            [
                { transform: `translateX(${offset}px)`, opacity: 0.72 },
                { transform: 'translateX(0px)', opacity: 1 },
            ],
            { duration: 210, easing: 'cubic-bezier(0.22, 1, 0.36, 1)' },
        )
        return
    }

    if (mode === 'curl') {
        const origin = dir >= 0 ? 'left center' : 'right center'
        const startAngle = dir >= 0 ? 9 : -9
        const startX = dir >= 0 ? 18 : -18
        targetEl.style.transformOrigin = origin
        const pageAnim = targetEl.animate(
            [
                { transform: `perspective(1600px) rotateY(${startAngle}deg) translateX(${startX}px)`, opacity: 0.82 },
                { transform: 'perspective(1600px) rotateY(0deg) translateX(0px)', opacity: 1 },
            ],
            { duration: 280, easing: 'cubic-bezier(0.22, 1, 0.36, 1)' },
        )
        pageAnim.onfinish = () => { targetEl.style.transformOrigin = '' }
        pageAnim.oncancel = () => { targetEl.style.transformOrigin = '' }

        const sweepFrom = dir >= 0 ? '55%' : '-55%'
        const sweepTo = dir >= 0 ? '-65%' : '65%'
        curlSheet.animate(
            [
                { transform: `translateX(${sweepFrom}) skewX(${dir >= 0 ? -4 : 4}deg)`, opacity: 0.95 },
                { transform: `translateX(${sweepTo}) skewX(${dir >= 0 ? -1 : 1}deg)`, opacity: 0 },
            ],
            { duration: 280, easing: 'cubic-bezier(0.22, 1, 0.36, 1)' },
        )
    }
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

const showCoverPage = (animate = false) => {
    if (!coverObjectUrl) return false
    closeFootnote()
    showingCover = true
    coverPage.classList.add('visible')
    if (animate)
        playPageTransition(coverPage, -1)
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

const hideCoverPage = (notify = true, animate = false) => {
    if (!showingCover) return
    showingCover = false
    coverPage.classList.remove('visible')
    if (animate && view)
        playPageTransition(view, 1)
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
        p, li, blockquote, dd, div {
            color: inherit !important;
            background-color: transparent !important;
        }
        p, li, blockquote, dd {
            font-family: inherit !important;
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
            font-family: inherit !important;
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
    root.setProperty('--curl-shadow', s.light ? 'rgba(0, 0, 0, 0.16)' : 'rgba(0, 0, 0, 0.50)')
    root.setProperty('--curl-crest', s.light ? 'rgba(255, 255, 255, 0.72)' : 'rgba(255, 255, 255, 0.10)')
}

const applyViewSettings = () => {
    applyRootColors(currentStyle)
    if (!view?.renderer) return
    if (!view.isFixedLayout) {
        const marginPreset = MARGIN_PRESETS[currentStyle.margins] ?? MARGIN_PRESETS.normal
        view.renderer.setAttribute('flow', currentStyle.paginated ? 'paginated' : 'scrolled')
        if (currentStyle.paginated && currentStyle.pageTransition === 'swipe')
            view.renderer.setAttribute('animated', '')
        else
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
            if (!showingCover)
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
            showCoverPage(false)

        await view.init({ lastLocation: resumeLocation, showTextStart: false })

        if (wantCover)
            showCoverPage(false)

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
            hideCoverPage(true, true)
        return
    }

    const atBookStart = Boolean(view.renderer?.atStart)
        && (currentStyle.paginated || (view.renderer?.start ?? 0) <= 2)
    if (normalized === 'prev' && coverObjectUrl && atBookStart) {
        showCoverPage(true)
        return
    }

    const beforeIndex = view.renderer?.getContents?.()?.[0]?.index
    const beforeCfi = view.lastLocation?.cfi

    if (normalized === 'next') {
        if (view.renderer?.atEnd) return
        await view.next()
        const afterIndex = view.renderer?.getContents?.()?.[0]?.index
        if (view.lastLocation?.cfi !== beforeCfi || afterIndex !== beforeIndex) {
            // Within a section, foliate-paginator already animates 'swipe' natively.
            playPageTransition(view, 1, { skipSwipe: afterIndex === beforeIndex })
        }
    } else if (normalized === 'prev') {
        if (atBookStart) return
        await view.prev()
        const afterIndex = view.renderer?.getContents?.()?.[0]?.index
        if (view.lastLocation?.cfi !== beforeCfi || afterIndex !== beforeIndex)
            playPageTransition(view, -1, { skipSwipe: afterIndex === beforeIndex })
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
        showCoverPage(false)
        return
    }
    hideCoverPage(false, false)
    view.goTo(target).catch(err => console.error(err))
}

const goToFraction = frac => {
    if (!view) return
    closeFootnote()
    if (coverObjectUrl && frac <= 0.0001) {
        showCoverPage(false)
        return
    }
    hideCoverPage(false, false)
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
