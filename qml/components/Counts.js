.pragma library

// A count with its noun, so a label reads "1 game" and "2 games". Pass the words in the
// label's own case ("GAME", "GAMES"); the plural defaults to the singular plus "s".
function text(value, singular, plural) {
    const count = Number(value) || 0
    return count + " " + (count === 1 ? singular : (plural || singular + "s"))
}

// Source scanners report counts as "Imported 32 installed game(s)". This reads
// "1 installed game" or "32 installed games" instead.
function inStatus(status) {
    return String(status || "").replace(/(\d+) ([^()]*?)game\(s\)/g,
                                        (match, count, words) => text(count, words + "game"))
}

function percent(share) {
    const value = Math.max(0, Math.min(1, Number(share) || 0)) * 100
    if (value > 0 && value < 1) return "<1%"
    return Math.round(value) + "%"
}

function busiestHour(byHour) {
    let best = -1
    let bestSeconds = 0
    for (const entry of byHour) {
        const seconds = Number(entry.seconds) || 0
        if (seconds > bestSeconds) {
            bestSeconds = seconds
            best = Number(entry.hour)
        }
    }
    return best < 0 ? "" : (best < 10 ? "0" : "") + best + ":00"
}

function busiestWeekday(byWeekday) {
    const names = ["Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"]
    let best = -1
    let bestSeconds = 0
    for (const entry of byWeekday) {
        const seconds = Number(entry.seconds) || 0
        if (seconds > bestSeconds) {
            bestSeconds = seconds
            best = Number(entry.weekday)
        }
    }
    return best < 0 || bestSeconds <= 0 ? "" : names[best]
}
