import './foliate-js/view.js'
import { FootnoteHandler } from './foliate-js/footnotes.js'
import { Overlayer } from './foliate-js/overlayer.js'

let backend = null
let view = null
let activeSearchId = 0
let lastWheelTime = 0

let currentStyle = {
    background: '#121212',
    foreground: '#e5e5e5',
    accent: '#ffd60a',
    selection: '#2a2a2a',
    light: false,
    fontSize: 19,
    lineHeight: 1.55,
    fontFamily: 'serif',
    maxColumnWidth: 720,
    paginated: true,
    justify: true,
}

const FONT_STACKS = {
    serif: 'Literata, "Source Serif 4", "Noto Serif", Georgia, "Liberation Serif", serif',
    sans: 'Inter, "Noto Sans", system-ui, -apple-system, sans-serif',
    mono: '"JetBrains Mono", "Fira Code", "Noto Sans Mono", monospace',
}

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

const buildReaderCSS = s => {
    const family = FONT_STACKS[s.fontFamily] ?? FONT_STACKS.serif
    return `
        @namespace epub "http://www.idpf.org/2007/ops";
        :root {
            color-scheme: ${s.light ? 'light' : 'dark'};
        }
        html, body {
            background: ${s.background} !important;
            color: ${s.foreground} !important;
            font-family: ${family} !important;
            font-size: ${s.fontSize}px !important;
            line-height: ${s.lineHeight} !important;
        }
        p, li, blockquote, dd, div {
            color: inherit !important;
            background-color: transparent !important;
        }
        p, li, blockquote, dd {
            font-family: inherit !important;
            line-height: ${s.lineHeight} !important;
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
}

const applyViewSettings = () => {
    applyRootColors(currentStyle)
    if (!view?.renderer) return
    if (!view.isFixedLayout) {
        view.renderer.setAttribute('flow', currentStyle.paginated ? 'paginated' : 'scrolled')
        view.renderer.setAttribute('max-inline-size', `${currentStyle.maxColumnWidth}px`)
        view.renderer.setAttribute('max-block-size', '1440px')
        view.renderer.setAttribute('gap', '6%')
        view.renderer.setAttribute('margin', '40px')
        view.renderer.setStyles?.(buildReaderCSS(currentStyle))
    }
}

const FORWARDED_KEYS = new Set([
    'ArrowLeft', 'ArrowRight', 'PageUp', 'PageDown', 'Home', 'End',
    ' ', 'Escape', '?', '/', '+', '=', '-', '0', '[', ']',
    'h', 'j', 'k', 'l', 'o', 'q', 't', 'b', 'm', 'f', 'a', 'g',
    'H', 'J', 'K', 'L', 'O', 'Q', 'T', 'B', 'M', 'F', 'A', 'G',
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

    // In scrolled mode let ArrowUp/ArrowDown and j/k scroll naturally unless
    // we want consistent navigation; Space/Arrows/Shortcuts still forward.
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
    if (!view || !currentStyle.paginated || view.isFixedLayout) return
    const now = performance.now()
    if (now - lastWheelTime < 140) return
    const delta = Math.abs(event.deltaX) > Math.abs(event.deltaY) ? event.deltaX : event.deltaY
    if (Math.abs(delta) < 12) return
    event.preventDefault()
    lastWheelTime = now
    if (delta > 0) view.next()
    else view.prev()
}

document.addEventListener('keydown', handleKeydown)
document.addEventListener('wheel', handleWheel, { passive: false })

const openBook = async (url, lastLocation) => {
    closeFootnote()
    activeSearchId++
    if (view) {
        view.close()
        view.remove()
        view = null
    }
    try {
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
            const fraction = typeof detail.fraction === 'number' && !Number.isNaN(detail.fraction)
                ? detail.fraction : 0
            const chapterLabel = detail.tocItem?.label?.trim() ?? ''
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
        })

        view.addEventListener('link', e => {
            if (footnoteHandler.handle(view.book, e))
                e.preventDefault()
        })

        await view.open(url)
        const { book } = view
        book.transformTarget?.addEventListener('data', ({ detail }) => {
            detail.data = Promise.resolve(detail.data).catch(err => {
                console.error(err)
                return ''
            })
        })

        applyViewSettings()
        await view.init({ lastLocation: lastLocation || undefined, showTextStart: !lastLocation })

        const title = formatLanguageMap(book.metadata?.title) || ''
        const author = formatContributor(book.metadata?.author) || ''
        const toc = flattenToc(book.toc)
        backend?.onBookLoaded(title, author, JSON.stringify(toc))
    } catch (err) {
        console.error(err)
        backend?.onBookError(err?.message || String(err))
    }
}

const closeBook = () => {
    closeFootnote()
    activeSearchId++
    if (view) {
        view.close()
        view.remove()
        view = null
    }
}

const navigate = action => {
    if (!view) return
    closeFootnote()
    switch (action) {
        case 'next': view.next(); break
        case 'prev': view.prev(); break
        case 'left': view.goLeft(); break
        case 'right': view.goRight(); break
        case 'back': view.history.back(); break
        case 'forward': view.history.forward(); break
    }
}

const goTo = target => {
    if (!view || !target) return
    closeFootnote()
    view.goTo(target).catch(err => console.error(err))
}

const goToFraction = frac => {
    if (!view) return
    closeFootnote()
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
