const search = document.querySelector('.search');
const input = document.querySelector('#filter');
const status = document.querySelector('#search-status');
const groups = Array.from(document.querySelectorAll('.command-group'), section => ({
    section,
    link: document.querySelector('.jump a[href="#' + section.id + '"]'),
    entries: Array.from(section.querySelectorAll('.cards li'), entry => ({
        entry,
        text: (entry.textContent + ' ' + (entry.dataset.search || '')).toLowerCase()
    }))
}));

function filterEntries() {
    const words = input.value.toLowerCase().trim().split(/\s+/).filter(Boolean);
    let total = 0;
    for (const { section, link, entries } of groups) {
        let matches = 0;
        for (const { entry, text } of entries) {
            const found = words.every(word => text.includes(word));
            entry.hidden = !found;
            if (found) matches++;
        }
        section.hidden = matches === 0;
        link.hidden = section.hidden;
        total += matches;
    }
    status.textContent = words.length === 0 ? '' :
        total === 0 ? 'No matching entries.' :
        total === 1 ? '1 matching entry.' : total + ' matching entries.';
}

search.hidden = false;
input.addEventListener('input', filterEntries);
filterEntries();
window.addEventListener('pageshow', filterEntries);
